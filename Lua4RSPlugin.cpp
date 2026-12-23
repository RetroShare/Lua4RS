#include <QIcon>
#include <QTranslator>
#include <QApplication>
#include <QString>
#include <QMessageBox>
#include <QIcon>

#include "lua4rs_version.h"
#include "gui/Lua4RSConfig.h"
#include "Lua4RSNotify.h"
#include "Lua4RSPlugin.h"
#include "gui/Lua4RSWidget.h"
#include "gui/Lua4RSToasterNotify.h"
#include "interface/L4RInterface.h"
#include "Lua/LuaCore.h"
#include "service/p3Lua4RS.h"
#ifdef LUA4RS_MCP
#include "mcp/McpServer.h"
#endif

#define LUA_ICON_LINK ":/images/lua_logo.png"

extern "C" {
#ifdef WIN32
    __declspec(dllexport)
#endif
    RsPlugin *RETROSHARE_PLUGIN_provide()
    {
        return new Lua4RSPlugin();
    }

    // This symbol contains the svn revision number grabbed from the executable.
    // It will be tested by RS to load the plugin automatically, since it is safe to load plugins
    // with same revision numbers, assuming that the revision numbers are up-to-date.
    //
#ifdef WIN32
    __declspec(dllexport)
#endif
    uint32_t RETROSHARE_PLUGIN_revision = 1;

    // This symbol contains the svn revision number grabbed from the executable.
    // It will be tested by RS to load the plugin automatically, since it is safe to load plugins
    // with same revision numbers, assuming that the revision numbers are up-to-date.
    //
#ifdef WIN32
    __declspec(dllexport)
#endif
    uint32_t RETROSHARE_PLUGIN_api = RS_PLUGIN_API_VERSION ;
}

Lua4RSPlugin::Lua4RSPlugin()
{
    _icon = nullptr;
    _mainpage = nullptr;
    _peers = nullptr;
    _pluginHandler = nullptr;
    _service = nullptr;
    _toaster = nullptr;
}

void Lua4RSPlugin::stop()
{
    if(!_service) return;
    if(_toaster) _toaster->detach(); // no events posted while RetroShare shuts down
#ifdef LUA4RS_MCP
    if(_service->mcpServer()) _service->mcpServer()->shutdown();
#endif
    _service->getCore()->requestStop();
    _service->fullstop();
    _service->getCore()->shutDown();
}

p3Config *Lua4RSPlugin::p3_config() const
{
    return (p3Config *)_service;
}

void Lua4RSPlugin::getPluginVersion(int &major, int &minor, int &build, int &svn_rev) const
{
    major = LUA4RS_MAJOR;
    minor = LUA4RS_MINOR;
    build = LUA4RS_BUILD;
    svn_rev = LUA4RS_COMMIT; // back to the commit: printf("%07x")
}

void Lua4RSPlugin::setInterfaces(RsPlugInInterfaces &interfaces)
{
    // get stuff
    _peers = interfaces.mPeers;

    if(_service == nullptr)
    {
        _service = new p3Lua4RS();
        L4R::L4RConfig = _service;
    }

    // setup other stuff
    L4R::L4RConfig->getCore()->notify()->start();
}

void Lua4RSPlugin::getLibraries(std::list<RsLibraryInfo> &libraries)
{
    libraries.push_back(RsLibraryInfo("Lua", LUA_RELEASE));
}

MainPage* Lua4RSPlugin::qt_page() const
{
    if(_mainpage == nullptr) {
#ifdef LUA4RS_MCP
        // GUI thread, config is loaded: keep the MCP endpoint mounted if enabled
        // (the JSON API server itself is created after this page).
        if(_service && _service->mcpServer()) _service->mcpServer()->startWatching();
#endif
        toaster(); // from now on rs.notify can ask RetroShare for a toaster
        _mainpage = new Lua4RSWidget();
        L4R::L4RConfig->getCore()->setUi(dynamic_cast<Lua4RSWidget*>(_mainpage));
    }

    return _mainpage ;
}

Lua4RSToasterNotify* Lua4RSPlugin::toaster() const
{
    // RetroShare keeps the pointer (Notify page): always the same object.
    if(!_toaster && _service) _toaster = new Lua4RSToasterNotify(_service->getCore()->notifications());
    return _toaster;
}

ToasterNotify* Lua4RSPlugin::qt_toasterNotify()
{
    return toaster();
}

QIcon* Lua4RSPlugin::qt_icon() const
{
    if(_icon == nullptr)
    {
        Q_INIT_RESOURCE(Lua4RS_images);
        _icon = new QIcon(LUA_ICON_LINK);
    }

    return _icon ;
}

QTranslator* Lua4RSPlugin::qt_translator(QApplication* /*app*/, const QString& languageCode, const QString& externalDir) const
{
    if (languageCode == "en") {
        return nullptr;
    }

    QTranslator* translator = new QTranslator();

    if (translator->load(externalDir + "/Lua4RS_" + languageCode + ".qm")) {
        return translator;
    } else if (translator->load(":/lang/Lua4RS_" + languageCode + ".qm")) {
        return translator;
    }

    delete(translator);
    return nullptr;
}

ConfigPage *Lua4RSPlugin::qt_config_page() const
{
    return new Lua4RSConfig();
}

QDialog *Lua4RSPlugin::qt_about_page() const
{
    static QMessageBox *about_dialog = nullptr;

    if(about_dialog == nullptr)
    {
        about_dialog = new QMessageBox();

        QString version = QString("%1.%2.%3").arg(LUA4RS_MAJOR).arg(LUA4RS_MINOR).arg(LUA4RS_BUILD);
        // RetroShare's Plugins page shows the commit as a decimal number
        if(LUA4RS_COMMIT) version += QString(" (%1)").arg(uint(LUA4RS_COMMIT), 7, 16, QChar('0'));

        QString text = QObject::tr("<h3>Lua4RS %1</h3><p>Lua scripting for RetroShare, with %2.</p>")
                           .arg(version, QString::fromLatin1(LUA_RELEASE));
        text += QObject::tr("<p>Scripts can run on their own: on a timer, when RetroShare starts or closes, "
                            "or when something happens, for example a friend comes online or a mail arrives. "
                            "They can also draw charts.</p>");
        text += QObject::tr("<p>Every script runs with an access level: <b>Read-only</b> reads RetroShare, "
                            "<b>Write</b> may also send chat and mail and change settings, <b>Trusted</b> "
                            "has full Lua, files and the JSON API. Only you approve a level, and only for the "
                            "exact code: a changed script runs read-only until you approve it again.</p>");
        text += QObject::tr("<p>A coding agent such as Claude Code can read, write and test scripts through "
                            "the MCP endpoint (MCP tab in the Lua4RS window). It cannot approve scripts.</p>");
        text += QObject::tr("<p>Contributors: sehraf, far*call, defnax and others<br/>"
                            "<a href=\"https://github.com/RetroShare/Lua4RS\">github.com/RetroShare/Lua4RS</a></p>");
        about_dialog->setWindowTitle(QObject::tr("About Lua4RS"));
        about_dialog->setTextFormat(Qt::RichText);
        about_dialog->setText(text);
        about_dialog->setStandardButtons(QMessageBox::Ok);
    }
    return about_dialog;
    
}

std::string Lua4RSPlugin::getShortPluginDescription() const
{
    return QApplication::translate("Lua4RS", "This plugin provides Lua scripting capabilities to RetroShare.").toUtf8().constData();
}

void Lua4RSPlugin::setPlugInHandler(RsPluginHandler *pgHandler)
{
    _pluginHandler = pgHandler;
}

std::string Lua4RSPlugin::getPluginName() const
{
    return QApplication::translate("Lua4RS", "Lua4RS").toUtf8().constData();
}

