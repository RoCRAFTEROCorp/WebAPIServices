# AltoriaPlay Player: Groups and Forums implementation

## Scope
Added separate **Groups** and **Forums** sections to the Qt Player. These are social/community groups and forums, not group chats. The Go backend and its authorization rules were not modified.

## Groups UI
- List public groups (`GET /groups`) and open group details/member roster (`GET /groups/{id}`).
- Create groups with name, description, optional external icon/cover URLs (`POST /groups`).
- Join and leave groups.
- List current user's group invitations and accept an invitation.
- Management actions: invite a confirmed friend, edit group name/description/icon/cover URLs, update join policy/member cap, list/create/edit/delete roles, change member role, remove/ban/unban members, transfer ownership, and delete group.
- Permission failures are displayed using the server's JSON error message; the client does not bypass server-side authorization.

## Forums UI
- List forums (`GET /forums`), load posts (`GET /forums/{id}/posts`), create posts, and reply to a selected post.
- Admin controls to create forums and update `locked` / `allow_replies` settings.
- Server-side permissions and locked-forum restrictions remain authoritative.

## API transport
Added `PlatformClient::apiRequest` to send authenticated JSON requests with the existing base URL, bearer token, Accept/User-Agent headers, and request timeout.

## Limitations
- Group icon/cover can currently be set using external HTTP(S) URLs. The backend's multipart local-file upload fields (`icon_file`, `cover_file`) are not yet exposed in the Player UI.
- The forums API documented by this backend has no endpoint to list replies, so the Player can create replies but cannot display reply threads.
- This is a source-level implementation. A Windows MSVC + Qt 6.12.1 build and live API test are still required.
