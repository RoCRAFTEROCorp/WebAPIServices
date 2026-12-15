#include "network/auth_dialog.hpp"

#include "network/auth.hpp"

#include <QByteArray>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFont>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace altoria::gui {
namespace {

QString apiMessage(const std::string& body, const QString& fallback) {
    const QByteArray bytes(body.data(), static_cast<qsizetype>(body.size()));
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error == QJsonParseError::NoError && document.isObject()) {
        const QString message = document.object().value(QStringLiteral("error")).toString().trimmed();
        if (!message.isEmpty()) return message;
        const QString detail = document.object().value(QStringLiteral("message")).toString().trimmed();
        if (!detail.isEmpty()) return detail;
    }
    const QString raw = QString::fromUtf8(bytes).trimmed();
    return raw.isEmpty() ? fallback : raw.left(700);
}

QString utf8ByteLengthText(const QString& value) {
    return QString::number(value.toUtf8().size());
}

} // namespace

AuthDialogResult showAuthDialog(QWidget* parent,
                                const QString& apiBase,
                                const QString& applicationName) {
    AuthDialogResult output;
    std::string securityError;
    const QByteArray apiBytes = apiBase.toUtf8();
    const std::string api = std::string(apiBytes.constData(), static_cast<size_t>(apiBytes.size()));
    if (!secure_api_base(api, securityError)) {
        output.error = QString::fromUtf8(securityError.data(), static_cast<qsizetype>(securityError.size()));
        return output;
    }

    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("AltoriaPlay Account — %1").arg(applicationName));
    dialog.setModal(true);
    dialog.setMinimumWidth(430);

    auto* layout = new QVBoxLayout(&dialog);
    auto* heading = new QLabel(QStringLiteral("Welcome to AltoriaPlay"), &dialog);
    QFont headingFont = heading->font();
    headingFont.setPointSize(15);
    headingFont.setBold(true);
    heading->setFont(headingFont);
    layout->addWidget(heading);

    auto* apiLabel = new QLabel(QStringLiteral("Account server: %1").arg(apiBase), &dialog);
    apiLabel->setWordWrap(true);
    apiLabel->setStyleSheet(QStringLiteral("color: palette(mid);"));
    layout->addWidget(apiLabel);

    auto* tabs = new QTabWidget(&dialog);
    auto* signInPage = new QWidget(tabs);
    auto* registerPage = new QWidget(tabs);
    auto* signInForm = new QFormLayout(signInPage);
    auto* registerForm = new QFormLayout(registerPage);

    auto* identity = new QLineEdit(signInPage);
    identity->setPlaceholderText(QStringLiteral("Username or email"));
    identity->setMaxLength(254);
    auto* signInPassword = new QLineEdit(signInPage);
    signInPassword->setEchoMode(QLineEdit::Password);
    signInPassword->setPlaceholderText(QStringLiteral("Password"));
    signInPassword->setMaxLength(256);
    signInForm->addRow(QStringLiteral("Username or email"), identity);
    signInForm->addRow(QStringLiteral("Password"), signInPassword);

    auto* username = new QLineEdit(registerPage);
    username->setPlaceholderText(QStringLiteral("3–32 letters, numbers or underscores"));
    username->setMaxLength(32);
    auto* email = new QLineEdit(registerPage);
    email->setPlaceholderText(QStringLiteral("you@example.com"));
    email->setMaxLength(254);
    auto* registerPassword = new QLineEdit(registerPage);
    registerPassword->setEchoMode(QLineEdit::Password);
    registerPassword->setPlaceholderText(QStringLiteral("At least 8 characters"));
    registerPassword->setMaxLength(128);
    auto* confirmPassword = new QLineEdit(registerPage);
    confirmPassword->setEchoMode(QLineEdit::Password);
    confirmPassword->setPlaceholderText(QStringLiteral("Enter the password again"));
    confirmPassword->setMaxLength(128);
    registerForm->addRow(QStringLiteral("Username"), username);
    registerForm->addRow(QStringLiteral("Email"), email);
    registerForm->addRow(QStringLiteral("Password"), registerPassword);
    registerForm->addRow(QStringLiteral("Confirm password"), confirmPassword);

    tabs->addTab(signInPage, QStringLiteral("Sign In"));
    tabs->addTab(registerPage, QStringLiteral("Create Account"));
    layout->addWidget(tabs);

    auto* status = new QLabel(&dialog);
    status->setWordWrap(true);
    status->setMinimumHeight(36);
    status->setStyleSheet(QStringLiteral("color: palette(text);"));
    layout->addWidget(status);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QPushButton* submit = buttons->button(QDialogButtonBox::Ok);
    submit->setText(QStringLiteral("Sign In"));
    layout->addWidget(buttons);

    QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [=](int index) {
        submit->setText(index == 0 ? QStringLiteral("Sign In") : QStringLiteral("Create Account"));
        status->clear();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    AuthDialogResult completed;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        const bool registering = tabs->currentIndex() == 1;
        QString validationError;
        AuthResult authResult;

        if (!registering) {
            const QString enteredIdentity = identity->text().trimmed();
            const QString password = signInPassword->text();
            if (enteredIdentity.isEmpty() || password.isEmpty()) {
                validationError = QStringLiteral("Enter your username/email and password.");
            } else {
                const QByteArray identityBytes = enteredIdentity.toUtf8();
                const QByteArray passwordBytes = password.toUtf8();
                authResult = studio_login(api,
                    std::string(identityBytes.constData(), static_cast<size_t>(identityBytes.size())),
                    std::string(passwordBytes.constData(), static_cast<size_t>(passwordBytes.size())));
            }
        } else {
            const QString enteredUsername = username->text().trimmed();
            const QString enteredEmail = email->text().trimmed();
            const QString password = registerPassword->text();
            const QString confirmation = confirmPassword->text();
            static const QRegularExpression usernamePattern(QStringLiteral("^[A-Za-z0-9_]{3,32}$"));
            if (!usernamePattern.match(enteredUsername).hasMatch()) {
                validationError = QStringLiteral("Username must contain 3–32 letters, numbers or underscores.");
            } else if (enteredEmail.isEmpty() || enteredEmail.size() > 254 || !enteredEmail.contains('@')) {
                validationError = QStringLiteral("Enter a valid email address.");
            } else if (password.toUtf8().size() < 8 || password.toUtf8().size() > 72) {
                validationError = QStringLiteral("Password must be 8–72 UTF-8 bytes (current length: %1 bytes).")
                    .arg(utf8ByteLengthText(password));
            } else if (password != confirmation) {
                validationError = QStringLiteral("The password and confirmation do not match.");
            } else {
                const QByteArray usernameBytes = enteredUsername.toUtf8();
                const QByteArray emailBytes = enteredEmail.toUtf8();
                const QByteArray passwordBytes = password.toUtf8();
                authResult = studio_register(api,
                    std::string(usernameBytes.constData(), static_cast<size_t>(usernameBytes.size())),
                    std::string(emailBytes.constData(), static_cast<size_t>(emailBytes.size())),
                    std::string(passwordBytes.constData(), static_cast<size_t>(passwordBytes.size())));
            }
        }

        if (!validationError.isEmpty()) {
            status->setText(validationError);
            return;
        }
        if (!authResult.ok) {
            status->setText(apiMessage(authResult.body,
                authResult.http_status == 0
                    ? QStringLiteral("Could not connect to the AltoriaPlay account server.")
                    : QStringLiteral("Authentication failed (HTTP %1).").arg(authResult.http_status)));
            return;
        }
        if (authResult.token.empty()) {
            status->setText(QStringLiteral("The API did not return a session token. Check the server authentication response.") );
            return;
        }

        const AuthResult verified = studio_me(api, authResult.token);
        if (!verified.ok) {
            status->setText(QStringLiteral("The account request succeeded, but the returned session could not be verified: %1")
                .arg(apiMessage(verified.body, QStringLiteral("HTTP %1").arg(verified.http_status))));
            return;
        }

        completed.authenticated = true;
        completed.accountCreated = registering;
        completed.token = authResult.token;
        dialog.accept();
    });

    identity->setFocus();
    if (dialog.exec() != QDialog::Accepted || !completed.authenticated) {
        completed.authenticated = false;
        return completed;
    }
    return completed;
}

} // namespace altoria::gui
