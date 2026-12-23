#ifndef LUA4RS_TOASTERNOTIFY_H
#define LUA4RS_TOASTERNOTIFY_H

#include <retroshare/rsevents.h>

#include "gui/common/ToasterNotify.h"
#include "Lua/LuaNotifications.h"

// Shows LuaNotifications as RetroShare toasters (GUI thread).
//
// RetroShare asks plugins for a toaster only while it handles an event that
// none of its own toasters handled (RsGUIEventManager::async_handleIncomingEvent),
// at most one per event. So each message rings a bell: an empty event of
// Lua4RS's own dynamic type, which reaches exactly that place. The event
// carries no text: JSON API event streams see every event.
class Lua4RSToasterNotify : public ToasterNotify
{
    Q_OBJECT
public:
    explicit Lua4RSToasterNotify(LuaNotifications& notifications, QObject* parent = nullptr);
    ~Lua4RSToasterNotify() override;

    // Stop ringing (plugin shutdown, rsEvents may go away).
    void detach();

    // Two switches on RetroShare's Notify page (tags "script", "failure").
    bool hasSettings(QString& mainName, QMap<QString, QString>& tagAndTexts) override;
    bool notifyEnabled(QString tag) override;
    void setNotifyEnabled(QString tag, bool enabled) override;
    ToasterItem* toasterItem() override;
    ToasterItem* testToasterItem(QString tag) override;

private:
    ToasterItem* makeItem(const LuaNotifications::Message& message);
    void ring();

    LuaNotifications& _notifications;
    RsEventType _bellType;
    int _handedOut = 0; // toasters given to RetroShare and not yet deleted by it
};

#endif // LUA4RS_TOASTERNOTIFY_H
