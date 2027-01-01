#include "SecretDialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "Lua/LuaSecrets.h"

SecretDialog::SecretDialog(LuaSecrets& secrets, const QString& name, const QString& host, QWidget* parent)
    : QDialog(parent), _secrets(secrets), _replace(!name.isEmpty()),
      _name(new QLineEdit(name, this)), _host(new QLineEdit(host, this)),
      _value(new QLineEdit(this)), _error(new QLabel(this))
{
    setWindowTitle(_replace ? tr("Replace secret") : tr("Add secret"));
    _name->setMaxLength(LuaSecrets::kMaxName);
    _name->setReadOnly(_replace);
    _name->setPlaceholderText("ntfy");
    _host->setPlaceholderText("ntfy.sh");
    _value->setEchoMode(QLineEdit::Password);
    _error->setWordWrap(true);
    _error->setTextFormat(Qt::PlainText);

    auto hint = new QLabel(tr("The value is only sent to this host, over https. It is not shown again."), this);
    hint->setWordWrap(true);

    auto form = new QFormLayout;
    form->addRow(tr("Name in scripts:"), _name);
    form->addRow(tr("Host:"), _host);
    form->addRow(tr("Value (token):"), _value);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &SecretDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SecretDialog::reject);

    auto layout = new QVBoxLayout(this);
    layout->addWidget(hint);
    layout->addLayout(form);
    layout->addWidget(_error);
    layout->addStretch(1);
    layout->addWidget(buttons);
    setMinimumWidth(420);
    if(_replace) _value->setFocus();
}

void SecretDialog::accept()
{
    const QString name = _name->text().trimmed();
    if(!_replace && _secrets.contains(name))
    {
        _error->setText(tr("There is already a secret with this name."));
        _name->setFocus();
        return;
    }
    switch(_secrets.set(name, _host->text(), _value->text().trimmed())) // a copied token often has a line break
    {
    case LuaSecrets::Error::None:
        QDialog::accept();
        return;
    case LuaSecrets::Error::Name:
        _error->setText(tr("The name may only have the letters a-z and A-Z, digits, - and _."));
        _name->setFocus();
        return;
    case LuaSecrets::Error::Host:
        _error->setText(tr("Enter only the host the token belongs to, e.g. ntfy.sh or example.org:8443. Only https is possible."));
        _host->setFocus();
        return;
    case LuaSecrets::Error::Value:
        _error->setText(tr("The value needs %1 to %2 characters: letters, digits and common symbols, no spaces.")
                        .arg(LuaSecrets::kMinValue).arg(LuaSecrets::kMaxValue));
        _value->setFocus();
        return;
    case LuaSecrets::Error::TooMany:
        _error->setText(tr("There are already %1 secrets, more are not possible. Delete one you no longer need.")
                        .arg(LuaSecrets::kMaxSecrets));
        return;
    }
}
