# Build fix: Qt 6.12 Player avatar colors

This update fixes `src/player/main.cpp` in `PlayerWindow::editAvatarColors()`.

- Removed `QString::fromLatin1(part)`, because `part` is already a `QString`.
- Passed the label text as the third argument to `QInputDialog::getText()` and kept the remaining arguments in Qt's expected order.
- Used explicit `QStringLiteral` values for the body-part names and prompt strings.

The earlier CMake source-directory/cache mismatch is separate from this C++ compile error. In the supplied build log, the subsequent CMake configuration succeeded and compilation proceeded to the Player target.
