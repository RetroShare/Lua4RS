#ifndef LUA4RSCONFIG_H
#define LUA4RSCONFIG_H

#include <retroshare-gui/configpage.h>

namespace Ui {
class Lua4RSConfig;
}

// Lua4RS page in RetroShare's settings. Like RetroShare's own pages it applies
// every change at once (RetroShare no longer calls save()).
class Lua4RSConfig : public ConfigPage
{
    Q_OBJECT

public:
    explicit Lua4RSConfig(QWidget *parent = nullptr);
    ~Lua4RSConfig();

    void load() override;

    QPixmap iconPixmap() const override { return QPixmap(":/images/lua_logo.png"); }
    QString pageName() const override { return "Lua4RS"; }
    QString helpText() const override;

private:
    void loadSecrets();
    QString selectedSecret() const; // empty: none
    void editSecret(const QString& name); // empty: a new one
    void deleteSecret();

    Ui::Lua4RSConfig *ui;
};

#endif // LUA4RSCONFIG_H
