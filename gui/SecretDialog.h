#pragma once

#include <QDialog>

class LuaSecrets;
class QLabel;
class QLineEdit;

// Adds a secret for http.*, or replaces one: then the value has to be entered
// again, also for another host, so a stored value cannot be sent elsewhere.
class SecretDialog : public QDialog
{
    Q_OBJECT
public:
    // name: secret to replace (fixed), empty for a new one
    SecretDialog(LuaSecrets& secrets, const QString& name, const QString& host, QWidget* parent = nullptr);

    void accept() override; // stores it, stays open with a message if something is wrong

private:
    LuaSecrets& _secrets;
    const bool _replace;
    QLineEdit* _name;
    QLineEdit* _host;
    QLineEdit* _value;
    QLabel* _error;
};
