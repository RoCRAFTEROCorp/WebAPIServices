#pragma once

#include <QString>
#include <string>

class QWidget;

namespace altoria::gui {

struct AuthDialogResult {
    bool authenticated = false;
    bool accountCreated = false;
    std::string token;
    QString error;
};

// Shows a shared sign-in / account-creation dialog for Studio and Player.
// A successful registration is already authenticated by the Go API; the
// returned token must be stored in the calling application's own keyring slot.
AuthDialogResult showAuthDialog(QWidget* parent,
                                const QString& apiBase,
                                const QString& applicationName);

} // namespace altoria::gui
