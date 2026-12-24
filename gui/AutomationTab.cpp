#include "AutomationTab.h"
#include "ui_AutomationTab.h"

#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStringList>

#include "Lua/LuaEventCatalog.h"
#include "Lua/LuaTriggerTags.h"

AutomationTab::AutomationTab(QWidget* parent) : QWidget(parent), ui(new Ui::AutomationTab)
{
    ui->setupUi(this);
    fillEventList();
    ui->automationSettingsLayout->insertWidget(ui->automationSettingsLayout->indexOf(ui->eventLabel) + 1, _eventList, 1);
    connect(_eventList, &QListWidget::itemChanged, this, &AutomationTab::notifyChanged);
    for(auto box : findChildren<QCheckBox*>())
        connect(box, &QCheckBox::toggled, this, [this]() { updateEnabled(); notifyChanged(); });
    connect(ui->spb_everycount, QOverload<int>::of(&QSpinBox::valueChanged), this, &AutomationTab::notifyChanged);
    connect(ui->dd_everyunits, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AutomationTab::notifyChanged);
    for(auto field : findChildren<QDateTimeEdit*>())
        connect(field, &QDateTimeEdit::dateTimeChanged, this, &AutomationTab::notifyChanged);

    _otherEvents = new QLabel(this);
    _otherEvents->setWordWrap(true);
    _removeOtherEvents = new QPushButton(tr("Remove these triggers"), this);
    ui->automationTabLayout->addWidget(_otherEvents);
    ui->automationTabLayout->addWidget(_removeOtherEvents, 0, Qt::AlignLeft);
    connect(_removeOtherEvents, &QPushButton::clicked, this, [this]() {
        _dropOtherEvents = true;
        _otherEvents->setText(tr("Other event triggers will be removed when you save."));
        _removeOtherEvents->hide();
        notifyChanged();
    });
    load(false, LuaTriggers());
}

AutomationTab::~AutomationTab() { delete ui; }

void AutomationTab::notifyChanged()
{
    if(!_loading) emit changed();
}

// Startup, shutdown and one checkable entry per event of the catalog (same
// events the MCP agent sees), under headings. A list, not checkboxes: it
// fits any width and scrolls.
void AutomationTab::fillEventList()
{
    _eventList = new QListWidget(this);
    _eventList->setMinimumHeight(120);
    const auto addHeading = [this](const QString& text) {
        auto item = new QListWidgetItem(text, _eventList);
        item->setFlags(Qt::ItemIsEnabled); // no check box, not selectable
        QFont font = _eventList->font();
        font.setBold(true);
        item->setFont(font);
    };
    const auto addEntry = [this](const QString& text) {
        auto item = new QListWidgetItem(text, _eventList);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        return item;
    };
    const auto groupTitle = [](LuaEventGroup group) {
        switch(group)
        {
        case LuaEventGroup::Chat: return tr("Chat");
        case LuaEventGroup::Mail: return tr("Mail");
        case LuaEventGroup::Friends: return tr("Friends");
        case LuaEventGroup::Files: return tr("Files");
        case LuaEventGroup::System: return tr("Network and system");
        }
        return QString();
    };
    addHeading("RetroShare");
    _startupItem = addEntry(tr("RetroShare starts"));
    _startupItem->setToolTip(tr("Runs once, some seconds after RetroShare started (set in RetroShare's settings, page Lua4RS). "
                                "The script gets no args."));
    _shutdownItem = addEntry(tr("RetroShare closes"));
    _shutdownItem->setToolTip(tr("Runs once while RetroShare closes. The script gets no args, and rs.runLater has no effect."));
    const LuaEventInfo* previous = nullptr;
    for(const LuaEventInfo& event : luaEventCatalog())
    {
        if(!previous || previous->group != event.group) addHeading(groupTitle(event.group));
        previous = &event;
        QListWidgetItem* item = addEntry(tr(event.label));
        QString tip = QString::fromUtf8(event.description);
        if(!event.args.empty())
        {
            tip += "\n\n" + tr("The script gets in args:");
            for(const auto& field : event.args)
                tip += QString("\n  args.%1: %2").arg(QString::fromUtf8(field.first), QString::fromUtf8(field.second));
        }
        item->setToolTip(tip + "\n\n" + tr("Name for agents: %1").arg(event.name));
        _eventItems[event.id] = item;
    }
}

void AutomationTab::load(bool enabled, const LuaTriggers& triggers)
{
    _loading = true;
    ui->cbx_enable->setChecked(enabled);
    ui->cbx_timeconstraint->setChecked(triggers.window);
    ui->tied_timefrom->setTime(triggers.windowFrom);
    ui->tied_timeto->setTime(triggers.windowTo);
    ui->cb_every->setChecked(triggers.every);
    ui->spb_everycount->setValue(triggers.every ? int(triggers.everyAmount) : 5);
    ui->dd_everyunits->setCurrentIndex(triggers.every && triggers.everyUnit < 5 ? int(triggers.everyUnit) : 1);
    ui->cb_once->setChecked(triggers.once);
    ui->dte_runonce->setDateTime(triggers.once ? triggers.onceAt : QDateTime::currentDateTime().addSecs(3600));
    _startupItem->setCheckState(triggers.startup ? Qt::Checked : Qt::Unchecked);
    _shutdownItem->setCheckState(triggers.shutdown ? Qt::Checked : Qt::Unchecked);
    for(const auto& item : _eventItems)
        item.second->setCheckState(triggers.eventIds.contains(item.first) ? Qt::Checked : Qt::Unchecked);
    _otherIds.clear();
    for(uint id : triggers.eventIds)
        if(!_eventItems.count(id)) _otherIds << id;
    updateOtherEvents();
    updateEnabled();
    _loading = false;
}

bool AutomationTab::automatic() const { return ui->cbx_enable->isChecked(); }

LuaTriggers AutomationTab::triggers() const
{
    LuaTriggers triggers;
    triggers.window = ui->cbx_timeconstraint->isChecked();
    triggers.windowFrom = ui->tied_timefrom->time();
    triggers.windowTo = ui->tied_timeto->time();
    triggers.every = ui->cb_every->isChecked();
    if(triggers.every) { triggers.everyAmount = uint(ui->spb_everycount->value()); triggers.everyUnit = uint(ui->dd_everyunits->currentIndex()); }
    triggers.once = ui->cb_once->isChecked();
    if(triggers.once) triggers.onceAt = ui->dte_runonce->dateTime();
    triggers.startup = _startupItem->checkState() == Qt::Checked;
    triggers.shutdown = _shutdownItem->checkState() == Qt::Checked;
    // Event ids that are not in the catalog survive a save unless removed.
    if(!_dropOtherEvents) triggers.eventIds = _otherIds;
    for(const auto& item : _eventItems)
        if(item.second->checkState() == Qt::Checked) triggers.eventIds << item.first;
    return triggers;
}

AutomationTab::Problem AutomationTab::problem() const
{
    if(automatic() && ui->cb_once->isChecked() && ui->dte_runonce->dateTime() <= QDateTime::currentDateTime())
        return { tr("Check the schedule"), tr("Choose a future time for the one-time run.") };
    if(automatic() && ui->cbx_timeconstraint->isChecked())
    {
        const QTime from = ui->tied_timefrom->time(), to = ui->tied_timeto->time();
        const QTime once = ui->dte_runonce->time();
        if(from >= to || (ui->cb_once->isChecked() && (once < from || once > to)))
            return { tr("Check the time window"), tr("Choose an end time after the start time. A one-time run must fall inside that window.") };
    }
    if(!LuaTriggers::intervalSeconds(uint(ui->spb_everycount->value()), uint(ui->dd_everyunits->currentIndex())))
        return { tr("Check the interval"), tr("Choose a shorter repeat interval.") };
    return {};
}

void AutomationTab::saved()
{
    if(_dropOtherEvents) _otherIds.clear();
    updateOtherEvents();
}

void AutomationTab::setLastRun(const QString& text, const QString& tip)
{
    ui->lbl_everylastrun->setVisible(!text.isEmpty());
    ui->lbl_everylastrun->setText(text);
    ui->lbl_everylastrun->setToolTip(tip);
}

void AutomationTab::updateOtherEvents()
{
    _dropOtherEvents = false;
    QStringList others;
    for(uint id : _otherIds) others << QString::number(id);
    _otherEvents->setText(tr("Also triggered by events Lua4RS no longer offers (ids %1). "
                             "They never fire; remove them.").arg(others.join(", ")));
    _otherEvents->setVisible(!others.isEmpty());
    _removeOtherEvents->setVisible(!others.isEmpty());
}

void AutomationTab::updateEnabled()
{
    const bool on = automatic();
    _eventList->setEnabled(on);
    for(auto box : findChildren<QCheckBox*>())
        if(box != ui->cbx_enable) box->setEnabled(on);
    ui->spb_everycount->setEnabled(on && ui->cb_every->isChecked());
    ui->dd_everyunits->setEnabled(on && ui->cb_every->isChecked());
    ui->dte_runonce->setEnabled(on && ui->cb_once->isChecked());
    ui->tied_timefrom->setEnabled(on && ui->cbx_timeconstraint->isChecked());
    ui->tied_timeto->setEnabled(on && ui->cbx_timeconstraint->isChecked());
}

QMap<int, Lua4RSTextEdit::LineMark> AutomationTab::triggerMarks(const QString& code) const
{
    QMap<int, Lua4RSTextEdit::LineMark> marks;
    using State = Lua4RSTextEdit::LineMark::State;
    const bool automatic = ui->cbx_enable->isChecked();
    const QString click = "\n" + tr("Click to set it up in the Automation tab. It takes effect when you save.");
    for(const LuaTriggerTag& tag : luaTriggerTags(code))
    {
        Lua4RSTextEdit::LineMark mark{ State::Invalid, QString() };
        switch(tag.error)
        {
        case LuaTriggerTag::Error::Syntax:
            mark.tip = tr("Not understood. Write for example:") +
                       "\n-- @trigger every 15 minutes\n-- @trigger event chat_message";
            break;
        case LuaTriggerTag::Error::Interval:
            mark.tip = tr("Suggested intervals must be at least 10 seconds and not extremely long.");
            break;
        case LuaTriggerTag::Error::SecondTimer:
            mark.tip = tr("A script has only one repeat timer; the first line counts.");
            break;
        case LuaTriggerTag::Error::UnknownEvent:
            mark.tip = tr("Unknown event. The names are in the tooltips of the events in the Automation tab.");
            break;
        case LuaTriggerTag::Error::None:
        {
            bool set = false;
            QString what;
            if(tag.every)
            {
                set = ui->cb_every->isChecked() &&
                      LuaTriggers::intervalSeconds(uint(ui->spb_everycount->value()), uint(ui->dd_everyunits->currentIndex())) ==
                      LuaTriggers::intervalSeconds(tag.amount, tag.unit); // 60 minutes = 1 hour
                what = tr("Repeat: %1 %2").arg(tag.amount).arg(ui->dd_everyunits->itemText(int(tag.unit)));
            }
            else
            {
                const QListWidgetItem* item = _eventItems.at(tag.eventId);
                set = item->checkState() == Qt::Checked;
                what = tr("Event: %1").arg(item->text());
            }
            mark.state = set && automatic ? State::Active : State::Available;
            mark.tip = tr("The script suggests this trigger.") + "\n" + what +
                       (set && automatic ? "\n" + tr("It is set up.") : click);
            break;
        }
        }
        marks.insert(tag.line, mark);
    }
    return marks;
}

QString AutomationTab::applySuggestion(const QString& code, int line)
{
    for(const LuaTriggerTag& tag : luaTriggerTags(code))
    {
        if(tag.line != line || tag.error != LuaTriggerTag::Error::None) continue;
        // One click, one trigger. With automation on, the others stay (only the
        // repeat timer is replaced). With automation off none is active: those
        // still set from earlier must not come back with this one.
        const bool wasAutomatic = ui->cbx_enable->isChecked();
        if(!wasAutomatic)
        {
            for(QCheckBox* box : { ui->cb_every, ui->cb_once }) box->setChecked(false);
            for(QListWidgetItem* item : { _startupItem, _shutdownItem }) item->setCheckState(Qt::Unchecked);
            for(const auto& item : _eventItems) item.second->setCheckState(Qt::Unchecked);
        }
        ui->cbx_enable->setChecked(true);
        if(tag.every)
        {
            ui->cb_every->setChecked(true);
            ui->spb_everycount->setValue(int(tag.amount));
            ui->dd_everyunits->setCurrentIndex(int(tag.unit));
        }
        else _eventItems.at(tag.eventId)->setCheckState(Qt::Checked);
        return wasAutomatic ? tr("Trigger set up in the Automation tab. Save to apply.")
                            : tr("Automatic runs switched on with only this trigger. Save to apply.");
    }
    return QString();
}
