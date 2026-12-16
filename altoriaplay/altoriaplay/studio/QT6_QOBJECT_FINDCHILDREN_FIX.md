# Qt 6 Player build fix: GameSessionWindow discovery

## Error addressed

MSVC reported Qt's `static_assert`:

`No Q_OBJECT in the class passed to QObject::findChildren`

The failing expression was `findChildren<GameSessionWindow*>()` in the Player main window's `closeEvent`. `GameSessionWindow` is a local concrete `QMainWindow` subclass without `Q_OBJECT`, so Qt 6 rejects it as the template type for `findChildren`.

## Change

The close handler now copies `children()` and uses `dynamic_cast<GameSessionWindow*>` on each `QObject*` child before closing matching sessions. This preserves the existing ownership and close behavior without adding moc requirements or changing the window class.

Also changed a `QSet::remove(...) > 0` condition in `studio_window.cpp` to use its boolean result directly, eliminating MSVC warning C4804 reported in the supplied build log.

## Validation

Verified the source no longer contains the failing `findChildren<GameSessionWindow*>` expression and the revised close handler iterates QObject children. A Windows MSVC/Qt build was not run in this Linux environment; please rebuild with the same Windows toolchain.
