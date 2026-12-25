# Player group invitation client fix

- Replaced arbitrary numeric user-ID entry with a selector populated from the authenticated `/friends` list. The API returns confirmed friends, matching the server's `GroupInviteRequiresFriends` policy.
- Added a client-side group-chat check before offering the invitation action.
- Improved HTTP 403 feedback by displaying the API's JSON error message and explaining the remaining server-side requirements: the caller must be a member of the group and the invitee must be a confirmed friend.
- Kept the server authorization rules intact. The client cannot and should not bypass a 403 caused by missing group membership, disabled chat access, or a server policy.

Build target: `altoria-player` (Release).
