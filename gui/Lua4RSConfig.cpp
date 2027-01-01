#include <QHeaderView>
#include <QMessageBox>

#include <util/DateTime.h>
#include <util/misc.h>

#include "ui_Lua4RSConfig.h"
#include "Lua4RSConfig.h"
#include "SecretDialog.h"
#include "Lua/LuaCore.h"
#include "Lua/LuaSecrets.h"
#include "interface/L4RInterface.h"

namespace {
LuaSecrets& secrets() { return L4R::L4RConfig->getCore()->secrets(); }
}

Lua4RSConfig::Lua4RSConfig(QWidget *parent) :
    ConfigPage(parent),
    ui(new Ui::Lua4RSConfig)
{
    ui->setupUi(this);

    connect(ui->sb_startupDelay, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int seconds) {
        L4R::L4RConfig->setSecondsToStarUpEvent(uint(seconds));
    });

    ui->tw_secrets->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ui->tw_secrets->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    ui->tw_secrets->verticalHeader()->hide();
    const auto updateButtons = [this]() {
        const bool selected = !selectedSecret().isEmpty();
        ui->pb_secretReplace->setEnabled(selected);
        ui->pb_secretDelete->setEnabled(selected);
    };
    connect(ui->tw_secrets, &QTableWidget::itemSelectionChanged, this, updateButtons);
    connect(ui->pb_secretAdd, &QPushButton::clicked, this, [this]() { editSecret(QString()); });
    connect(ui->pb_secretReplace, &QPushButton::clicked, this, [this]() { editSecret(selectedSecret()); });
    connect(ui->pb_secretDelete, &QPushButton::clicked, this, &Lua4RSConfig::deleteSecret);
    updateButtons();
}

Lua4RSConfig::~Lua4RSConfig()
{
    delete ui;
}

void Lua4RSConfig::load()
{
    whileBlocking(ui->sb_startupDelay)->setValue(int(L4R::L4RConfig->getSecondsToStarUpEvent()));
    loadSecrets();
}

void Lua4RSConfig::loadSecrets()
{
    const auto list = secrets().list();
    ui->tw_secrets->clearContents();
    ui->tw_secrets->setRowCount(int(list.size()));
    for(int row = 0; row < int(list.size()); ++row)
    {
        const LuaSecrets::Info& info = list[size_t(row)];
        ui->tw_secrets->setItem(row, 0, new QTableWidgetItem(info.name));
        ui->tw_secrets->setItem(row, 1, new QTableWidgetItem(info.host));
        ui->tw_secrets->setItem(row, 2, new QTableWidgetItem(
            info.setAt.isValid() ? DateTime::formatDateTime(info.setAt.toLocalTime()) : QString()));
    }
    ui->tw_secrets->clearSelection();
}

QString Lua4RSConfig::selectedSecret() const
{
    const QList<QTableWidgetItem*> selected = ui->tw_secrets->selectedItems();
    return selected.isEmpty() ? QString() : ui->tw_secrets->item(selected.first()->row(), 0)->text();
}

void Lua4RSConfig::editSecret(const QString& name)
{
    QString host;
    for(const LuaSecrets::Info& info : secrets().list())
        if(info.name == name) host = info.host;
    SecretDialog dialog(secrets(), name, host, this);
    if(dialog.exec() == QDialog::Accepted) loadSecrets();
}

void Lua4RSConfig::deleteSecret()
{
    const QString name = selectedSecret();
    if(name.isEmpty()) return;
    if(QMessageBox::question(this, tr("Delete secret"),
                             tr("Delete the secret “%1”? Scripts that use it can no longer log in to the service.").arg(name),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    secrets().remove(name);
    loadSecrets();
}

QString Lua4RSConfig::helpText() const
{
    return tr("<h1>Lua4RS</h1>"
              "<p>Lua4RS runs Lua scripts inside RetroShare. Write and test them in the Lua4RS window.</p>"
              "<p><b>Startup trigger</b>: scripts with the trigger <i>RetroShare starts</i> run this many "
              "seconds after RetroShare has started. A change takes effect at the next start.</p>"
              "<p><b>Secrets</b>: tokens for web services. A script names one with <i>secret = \"name\"</i> and writes "
              "<i>{{secret}}</i> where the token belongs, e.g. in the header <i>Authorization</i>. Scripts never see the value.</p>"
              "<p>Timers, events and the other triggers are set per script in the <b>Automation</b> tab. "
              "What a script may do is shown in the <b>Access</b> column and changed with <b>Approve…</b>. "
              "The endpoint for coding agents is in the <b>MCP</b> tab.</p>");
}
