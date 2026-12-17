package main

import (
	"bytes"
	"net/url"
	"os"
	"slices"
	"strings"
	"testing"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
	"maunium.net/go/mautrix/pushrules"
)

// TestGroups: which messages of groups notify.
func TestGroups(t *testing.T) {
	hs := os.Getenv("TEST_HOMESERVER")
	if hs == "" || os.Getenv("TEST_DELEGATED") != "" {
		t.Skip("run test/run.sh")
	}
	tokens := strings.Split(os.Getenv("TEST_REGISTRATION_TOKENS"), ",")
	x := strings.ToLower(strings.NewReplacer("-", "x", "_", "y").Replace(hashToken(randomToken())[:6]))
	register(t, hs, "admin"+x, tokens...)
	anna, ben := newPhone(t, hs, register(t, hs, "anna"+x, tokens...)), newPhone(t, hs, register(t, hs, "ben"+x, tokens...))
	user := anna.Account.UserID
	create := func(name string) id.RoomID {
		room := must(ben.Client.CreateRoom(t.Context(), &mautrix.ReqCreateRoom{Name: name, Preset: "trusted_private_chat", Invite: []id.UserID{user},
			InitialState: []*event.Event{{Type: event.StateEncryption, Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}})).RoomID
		must(anna.Client.JoinRoomByID(t.Context(), room))
		until(t, name+" is ready", func() bool {
			r, _ := ben.DB.Room.Get(t.Context(), room)
			m, _ := ben.DB.CurrentState.Get(t.Context(), room, event.StateMember, string(user))
			return r != nil && r.EncryptionEvent != nil && m != nil && strings.Contains(string(m.Content), `"join"`)
		})
		return room
	}
	group, direct := create("Group"), create("Ben")
	if err := anna.Client.SetAccountData(t.Context(), "m.direct", map[id.UserID][]id.RoomID{ben.Account.UserID: {direct}}); err != nil {
		t.Fatal(err)
	}
	if err := anna.Client.PutPushRule(t.Context(), "global", pushrules.ContentRule, "pizza", &mautrix.ReqPutPushRule{Pattern: "pizza",
		Actions: []*pushrules.PushAction{{Action: pushrules.ActionNotify}, {Action: pushrules.ActionSetTweak, Tweak: pushrules.TweakHighlight, Value: true}}}); err != nil {
		t.Fatal(err)
	}

	tb := launch(t, &Config{DataDir: t.TempDir(), BaseURL: must(url.Parse("https://bridge.test")), MasterKey: bytes.Repeat([]byte{7}, 32),
		Homeservers: []string{user.Homeserver()}, ServerURLs: map[string]string{user.Homeserver(): hs}})
	page := tb.browser(t)
	page.ok("POST", "/web/login/password", "", map[string]string{"user": string(user), "password": password, "lang": "en"}, nil)
	page.ok("POST", "/web/verify", "", map[string]string{"key": anna.key}, nil)
	token := linkWatch(t, page)
	a := tb.account(user)
	until(t, "the bridge knows both chats", func() bool {
		g, _ := a.cli.DB.Room.Get(t.Context(), group)
		d, _ := a.cli.DB.Room.Get(t.Context(), direct)
		return g != nil && !isDM(g) && d != nil && isDM(d)
	})
	ben.say(t, direct, "the start")

	// say sends a message and checks whether it notifies. A direct message behind it shows that it was dealt with.
	texts := func() (out []string) {
		for _, rec := range must(tb.store.alertsAfter(user, 0, 100)) {
			out = append(out, must(a.incoming(t.Context(), rec)).Text)
		}
		return
	}
	say := func(text string, notifies bool, mentions ...id.UserID) {
		t.Helper()
		must(ben.Send(t.Context(), group, event.EventMessage, &event.MessageEventContent{MsgType: event.MsgText, Body: text,
			Mentions: &event.Mentions{UserIDs: mentions}}, false, true))
		until(t, text+": arrived", func() bool {
			return slices.ContainsFunc(must(a.messages(t.Context(), group, 5)), func(m Message) bool { return m.Text == text })
		})
		ben.say(t, direct, "after "+text)
		until(t, text+": dealt with", func() bool { return slices.Contains(texts(), "after "+text) })
		if got := slices.Contains(texts(), text); got != notifies {
			t.Errorf("%q notifies: %t", text, got)
		}
	}
	set := func(change map[string]any) {
		t.Helper()
		page.ok("POST", "/web/settings", "", change, nil)
	}

	if s := tb.store.settings(user); s.Groups != groupsPause || !s.FavouriteAlerts {
		t.Fatalf("settings of somebody new: %+v", s)
	}
	say("first", true)
	say("second", false)
	say("for Anna", true, user)
	say("third", false)
	say("who wants pizza", true)
	say("fourth", false)
	if n := a.unread(t.Context()); n != 2 {
		t.Errorf("%d unread chats instead of two", n)
	}

	// The pause ends when somebody reads the group, or after a while
	if err := a.markRead(t.Context(), group, 0); err != nil {
		t.Fatal(err)
	}
	handle := must(tb.store.chatHandle(user, group))
	until(t, "the group is read", func() bool { return must(a.hasRead(t.Context(), group, must(tb.store.lastAlert(user, handle)).Event)) })
	say("after reading", true)
	say("fifth", false)
	older := func(d time.Duration) {
		must(tb.store.db.Exec(`UPDATE alert SET at = at - ?`, d.Milliseconds()))
	}
	older(groupPause)
	say("after the pause", true)

	// An iPhone may open the watch app for a message that does not notify
	var opened struct{ Focus *ChatView }
	if err := a.markRead(t.Context(), direct, 0); err != nil {
		t.Fatal(err)
	}
	until(t, "the group is in front", func() bool {
		opened.Focus = nil
		page.ok("GET", "/api/open", token, nil, &opened)
		return opened.Focus != nil && opened.Focus.ID == handle
	})
	if opened.Focus.Quiet {
		t.Error("a new message does not vibrate")
	}
	older(focusFresh + time.Second)
	must(ben.Send(t.Context(), group, event.EventMessage, &event.MessageEventContent{MsgType: event.MsgText, Body: "sixth"}, false, true))
	until(t, "the same chat does not vibrate again", func() bool {
		opened.Focus = nil
		page.ok("GET", "/api/open", token, nil, &opened)
		return opened.Focus != nil && opened.Focus.ID == handle && opened.Focus.Quiet
	})

	set(map[string]any{"groups": "mentions"})
	older(groupPause)
	say("only talk", false)
	say("Anna again", true, user)
	if s := tb.store.settings(user); !s.FavouriteAlerts || !s.Popups || len(s.Quick) == 0 {
		t.Errorf("a page that knows fewer settings changed the others: %+v", s)
	}

	if err := anna.Client.AddTag(t.Context(), group, event.RoomTagFavourite, 0.5); err != nil {
		t.Fatal(err)
	}
	until(t, "the bridge knows the favourite", func() bool { return a.tagged(t.Context(), group, event.RoomTagFavourite) })
	say("in a favourite", true)
	say("in a favourite again", true)
	set(map[string]any{"favourite_alerts": false})
	say("no longer special", false)
	set(map[string]any{"groups": "all"})
	say("everything", true)
	say("really everything", true)
}
