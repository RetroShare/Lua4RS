#include "Lua4RSToasterNotify.h"

#include <memory>

#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

#include "gui/toaster/ToasterItem.h"

namespace {
// Empty: only makes RetroShare ask the plugin for a toaster.
struct Lua4RSBellEvent : RsEvent
{
    explicit Lua4RSBellEvent(RsEventType type) : RsEvent(type) {}
};

const char* kScriptTag = "script";
const char* kFailureTag = "failure";
const int kWidth = 300;
const int kMaxHeight = 400;
const int kTimeToLive = 10000; // ms, RetroShare's default of 3 s is too short to read

QLabel* plainLabel(const QString& text, QWidget* parent, bool bold = false)
{
    auto label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText); // never rich text: the text comes from scripts
    label->setWordWrap(true);
    label->setText(text);
    if(bold) { QFont font = label->font(); font.setBold(true); label->setFont(font); }
    return label;
}

// Built in code like RetroShare's toasters (frame "toasterFrame" takes the
// theme's style). Owned and deleted by ToasterItem.
QWidget* toasterWidget(const QString& header, const QString& title, const QString& text)
{
    auto widget = new QWidget();
    auto outer = new QHBoxLayout(widget);
    outer->setContentsMargins(0, 0, 0, 0);
    auto frame = new QFrame(widget);
    frame->setObjectName("toasterFrame");
    frame->setFrameShape(QFrame::WinPanel);
    frame->setFrameShadow(QFrame::Raised);
    outer->addWidget(frame);

    auto layout = new QVBoxLayout(frame);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    auto top = new QHBoxLayout();
    auto icon = new QLabel(frame);
    icon->setPixmap(QIcon(":/images/lua_logo.png").pixmap(16, 16));
    top->addWidget(icon);
    QLabel* headerLabel = plainLabel(header, frame, true);
    headerLabel->setWordWrap(false);
    headerLabel->setToolTip(header);
    top->addWidget(headerLabel, 1);
    auto close = new QToolButton(frame);
    close->setAutoRaise(true);
    close->setIcon(QIcon(":/images/closenormal.png"));
    close->setToolTip(QObject::tr("Close"));
    // Hiding is enough: RetroShare's toaster timer removes hidden toasters.
    QObject::connect(close, &QToolButton::clicked, widget, &QWidget::hide);
    top->addWidget(close);
    layout->addLayout(top);
    if(!title.isEmpty()) layout->addWidget(plainLabel(title, frame, true));
    if(!text.isEmpty()) layout->addWidget(plainLabel(text, frame));

    // RetroShare places the toaster by its size before showing it.
    widget->setFixedWidth(kWidth);
    widget->layout()->activate();
    const int height = widget->layout()->hasHeightForWidth() ? widget->layout()->totalHeightForWidth(kWidth)
                                                              : widget->sizeHint().height();
    widget->setFixedHeight(qBound(60, height, kMaxHeight));
    return widget;
}
}

Lua4RSToasterNotify::Lua4RSToasterNotify(LuaNotifications& notifications, QObject* parent) :
    ToasterNotify(parent), _notifications(notifications),
    _bellType(rsEvents ? rsEvents->getDynamicEventType("LUA4RS_TOASTER") : RsEventType::__NONE)
{
    const RsEventType type = _bellType;
    _notifications.setBell([type]() {
        if(rsEvents && type != RsEventType::__NONE) rsEvents->postEvent(std::make_shared<Lua4RSBellEvent>(type));
    });
    // Messages that came before the GUI was ready.
    if(_notifications.hasWaiting()) ring();
}

Lua4RSToasterNotify::~Lua4RSToasterNotify()
{
    detach();
}

void Lua4RSToasterNotify::detach()
{
    _notifications.setBell(nullptr);
    _bellType = RsEventType::__NONE;
}

void Lua4RSToasterNotify::ring()
{
    if(rsEvents && _bellType != RsEventType::__NONE) rsEvents->postEvent(std::make_shared<Lua4RSBellEvent>(_bellType));
}

bool Lua4RSToasterNotify::hasSettings(QString& mainName, QMap<QString, QString>& tagAndTexts)
{
    mainName = tr("Lua4RS");
    tagAndTexts.insert(kScriptTag, tr("Notifications from scripts (rs.notify)"));
    tagAndTexts.insert(kFailureTag, tr("Failed automatic script runs"));
    return true;
}

bool Lua4RSToasterNotify::notifyEnabled(QString tag)
{
    if(tag == kScriptTag) return _notifications.enabled(LuaNotifications::Kind::Script);
    if(tag == kFailureTag) return _notifications.enabled(LuaNotifications::Kind::Failure);
    return false;
}

void Lua4RSToasterNotify::setNotifyEnabled(QString tag, bool enabled)
{
    if(tag == kScriptTag) _notifications.setEnabled(LuaNotifications::Kind::Script, enabled);
    else if(tag == kFailureTag) _notifications.setEnabled(LuaNotifications::Kind::Failure, enabled);
}

ToasterItem* Lua4RSToasterNotify::toasterItem()
{
    if(auto message = _notifications.take()) return makeItem(*message);
    if(const int dropped = _notifications.takeDropped())
    {
        LuaNotifications::Message summary;
        summary.text = tr("%n more notification(s) not shown, see the Lua4RS log.", nullptr, dropped);
        return makeItem(summary);
    }
    return nullptr;
}

ToasterItem* Lua4RSToasterNotify::testToasterItem(QString tag)
{
    LuaNotifications::Message message;
    message.script = "example.lua";
    if(tag == kFailureTag)
    {
        message.kind = LuaNotifications::Kind::Failure;
        message.title = tr("Script failed");
        message.text = tr("example.lua:3: attempt to index a nil value (global 'args')");
    }
    else
    {
        message.title = tr("Title from the script");
        message.text = tr("Text from the script, e.g. which friend came online.");
    }
    return makeItem(message);
}

ToasterItem* Lua4RSToasterNotify::makeItem(const LuaNotifications::Message& message)
{
    const QString header = message.script.isEmpty() ? tr("Lua4RS")
                                                    : tr("Lua4RS · %1").arg(message.script);
    auto item = new ToasterItem(toasterWidget(header, message.title, message.text));
    item->timeToLive = kTimeToLive;
    // RetroShare shows at most three toasters and starts a waiting one only
    // when the next event comes: ring again when one of ours goes, for ours
    // still in its waiting list or in our queue.
    ++_handedOut;
    // QObject::destroyed, not ToasterItem::toasterItemDestroyed: on Windows a
    // pointer to a signal of retroshare.exe does not match in its moc code.
    connect(item, &QObject::destroyed, this, [this]() {
        --_handedOut;
        if(_handedOut > 0 || _notifications.hasWaiting()) ring();
    });
    return item;
}
