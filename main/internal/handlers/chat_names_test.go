package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strconv"
	"testing"
	"time"
)

func TestChatEndpointsExposeParticipantAndSenderUsernames(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	now := time.Now().Unix()
	insertUser := func(username string) int64 {
		t.Helper()
		res, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
			username, username+"@example.test", "not-used", 0, now,
		)
		if err != nil {
			t.Fatalf("insert %s: %v", username, err)
		}
		id, err := res.LastInsertId()
		if err != nil {
			t.Fatalf("read %s id: %v", username, err)
		}
		return id
	}
	peerID := insertUser("chat_peer")
	thirdID := insertUser("chat_third")

	dmRes, err := st.DB.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('dm','',?)`, now)
	if err != nil {
		t.Fatal(err)
	}
	dmID, _ := dmRes.LastInsertId()
	groupRes, err := st.DB.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('group','Project Team',?)`, now)
	if err != nil {
		t.Fatal(err)
	}
	groupID, _ := groupRes.LastInsertId()
	for _, member := range []struct{ chatID, userID int64 }{
		{dmID, 1}, {dmID, peerID},
		{groupID, 1}, {groupID, peerID}, {groupID, thirdID},
	} {
		if _, err := st.DB.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, member.chatID, member.userID); err != nil {
			t.Fatalf("insert chat member: %v", err)
		}
	}
	for _, message := range []struct {
		senderID int64
		body     string
	}{{1, "Hola desde mi cuenta"}, {peerID, "Hola desde la otra cuenta"}} {
		if _, err := st.DB.Exec(
			`INSERT INTO messages(chat_id,sender_id,body,created_at) VALUES(?,?,?,?)`,
			dmID, message.senderID, message.body, now,
		); err != nil {
			t.Fatalf("insert message: %v", err)
		}
	}

	listReq := httptest.NewRequest(http.MethodGet, "/chats", nil)
	listReq.Header.Set("Authorization", "Bearer "+token)
	listRec := httptest.NewRecorder()
	ListChats(st, am).ServeHTTP(listRec, listReq)
	if listRec.Code != http.StatusOK {
		t.Fatalf("list chats returned %d: %s", listRec.Code, listRec.Body.String())
	}
	var listResponse struct {
		Data []struct {
			ID      int64  `json:"id"`
			Kind    string `json:"kind"`
			Name    string `json:"name"`
			Members []struct {
				UserID   int64  `json:"user_id"`
				Username string `json:"username"`
				IsSelf   bool   `json:"is_self"`
			} `json:"members"`
		} `json:"data"`
	}
	if err := json.Unmarshal(listRec.Body.Bytes(), &listResponse); err != nil {
		t.Fatalf("decode chats: %v", err)
	}
	seenDM, seenGroup := false, false
	for _, chat := range listResponse.Data {
		memberNames := map[int64]string{}
		selfFound := false
		for _, member := range chat.Members {
			memberNames[member.UserID] = member.Username
			if member.UserID == 1 && member.IsSelf {
				selfFound = true
			}
		}
		if chat.ID == dmID {
			seenDM = true
			if memberNames[1] != "presence_user" || memberNames[peerID] != "chat_peer" || !selfFound {
				t.Fatalf("DM participants missing usernames/self marker: %#v", chat.Members)
			}
		}
		if chat.ID == groupID {
			seenGroup = true
			if memberNames[1] != "presence_user" || memberNames[peerID] != "chat_peer" || memberNames[thirdID] != "chat_third" {
				t.Fatalf("group participants missing usernames: %#v", chat.Members)
			}
		}
	}
	if !seenDM || !seenGroup {
		t.Fatalf("expected both DM and group in list; got %#v", listResponse.Data)
	}

	messagesReq := httptest.NewRequest(http.MethodGet, "/chats/"+strconv.FormatInt(dmID, 10)+"/messages", nil)
	messagesReq.Header.Set("Authorization", "Bearer "+token)
	messagesReq.SetPathValue("id", strconv.FormatInt(dmID, 10))
	messagesRec := httptest.NewRecorder()
	ListMessages(st, am, 50).ServeHTTP(messagesRec, messagesReq)
	if messagesRec.Code != http.StatusOK {
		t.Fatalf("list messages returned %d: %s", messagesRec.Code, messagesRec.Body.String())
	}
	var messagesResponse struct {
		Data []struct {
			SenderID       int64  `json:"sender_id"`
			SenderUsername string `json:"sender_username"`
			Sender         string `json:"sender"`
			Body           string `json:"body"`
		} `json:"data"`
	}
	if err := json.Unmarshal(messagesRec.Body.Bytes(), &messagesResponse); err != nil {
		t.Fatalf("decode messages: %v", err)
	}
	if len(messagesResponse.Data) != 2 {
		t.Fatalf("expected two messages, got %#v", messagesResponse.Data)
	}
	if messagesResponse.Data[0].SenderID != 1 || messagesResponse.Data[0].SenderUsername != "presence_user" || messagesResponse.Data[0].Sender != "presence_user" {
		t.Fatalf("own message username was not returned: %#v", messagesResponse.Data[0])
	}
	if messagesResponse.Data[1].SenderID != peerID || messagesResponse.Data[1].SenderUsername != "chat_peer" || messagesResponse.Data[1].Sender != "chat_peer" {
		t.Fatalf("peer message username was not returned: %#v", messagesResponse.Data[1])
	}
}
