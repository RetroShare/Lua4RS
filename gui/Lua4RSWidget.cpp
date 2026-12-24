#include "Lua4RSWidget.h"
#include "AccessText.h"
#include "ApprovalDialog.h"
#include "CanvasWidget.h"
#include "FunctionBrowser.h"
#include "McpPanel.h"
#include "ui_Lua4RSWidget.h"
#include "Lua/LuaCore.h"
#include "Lua/LuaList.h"
#include "Lua/BundledScripts.h"
#include "Lua/LuaEventCatalog.h"
#include "Lua/LuaTriggerTags.h"

#include <QListWidget>
#include "interface/L4RInterface.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QIcon>
#include <QMessageBox>
#include <QPushButton>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include "util/DateTime.h"

namespace {
class ScriptTableItem : public QTableWidgetItem
{
public:
    ScriptTableItem(const QString& text, bool enabled, const QString& name, int rank = 0)
        : QTableWidgetItem(text), _enabled(enabled), _name(name), _rank(rank) {}

    bool operator<(const QTableWidgetItem& other) const override
    {
        const auto& script = static_cast<const ScriptTableItem&>(other);
        if(_enabled != script._enabled)
        {
            // Keep enabled scripts first even when the user reverses the sort.
            const bool descending = tableWidget() &&
                tableWidget()->horizontalHeader()->sortIndicatorOrder() == Qt::DescendingOrder;
            return descending ? !_enabled : _enabled;
        }
        if(_rank != script._rank) return _rank < script._rank;
        return QString::localeAwareCompare(_name, script._name) < 0;
    }

private:
    bool _enabled;
    QString _name;
    int _rank;
};
}

Lua4RSWidget::Lua4RSWidget(QWidget* parent) :
    MainPage(parent), ui(new Ui::Lua4RSWidget),
    _lua(L4R::L4RConfig->getCore()), _network(new QNetworkAccessManager(this))
{
    ui->setupUi(this);
    // Changes by the MCP agent (emitted on this thread).
    connect(_lua, &LuaCore::scriptAboutToBeRemoved, this, &Lua4RSWidget::onScriptRemovedExternally);
    connect(_lua, &LuaCore::scriptChangedExternally, this, &Lua4RSWidget::onScriptChangedExternally);
    connect(_lua, &LuaCore::scriptTriggered, this, [this](const QString& name) {
        if(_activeContainer && !_draft && _activeContainer->getName() == name) updateTimerLastRun();
    }, Qt::QueuedConnection);
    // Drawings of all scripts, also of runs while this tab is hidden.
    connect(_lua, &LuaCore::canvasChanged, this, [this](const QString& name, const LuaDrawing& drawing) {
        _drawings[name] = drawing;
        if(_activeContainer && _activeContainer->getName() == name) _canvas->setDrawing(drawing);
    }, Qt::QueuedConnection);
    _plannedTimer = new QTimer(this);
    _plannedTimer->setInterval(1000);
    connect(_plannedTimer, &QTimer::timeout, this, &Lua4RSWidget::updatePlannedRuns);
    connect(_lua, &LuaCore::runLaterChanged, this, &Lua4RSWidget::updatePlannedRuns, Qt::QueuedConnection);
    ui->tw_allscripts->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->tw_allscripts, &QWidget::customContextMenuRequested, this, &Lua4RSWidget::showScriptMenu);
    connect(_lua, &LuaCore::manualRunFinished, this, [this](bool success) {
        _running = false;
        ui->runStatus->setText(success ? tr("Finished. Results appear in Output.") : tr("Script failed - see Output."));
        updateEditorState();
    }, Qt::QueuedConnection);
    ui->workspaceSplitter->setSizes({270, 670, 290});
    ui->editorSplitter->setSizes({500, 190});
    ui->workspaceSplitter->setStretchFactor(1, 1);
    ui->editorSplitter->setStretchFactor(0, 1);
    ui->tw_allscripts->verticalHeader()->hide();
    ui->tw_allscripts->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui->tw_allscripts->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    ui->tw_allscripts->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    ui->tw_allscripts->setSortingEnabled(true);
    ui->tw_allscripts->sortItems(0);
    ui->pte_luacode->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    ui->tb_output->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    ui->tb_output->setMaximumBlockCount(5000);
    ui->tb_log->setMaximumBlockCount(2000);
    FunctionBrowser::setup(ui->tw_hints, _lua->bindings());
    _canvas = new CanvasWidget(ui->editorTabs);
    ui->editorTabs->addTab(_canvas, tr("Canvas"));
    ui->editorTabs->setTabToolTip(ui->editorTabs->indexOf(_canvas),
                                  tr("What the selected script drew with the canvas functions in its last run. "
                                     "Right-click to copy it as an image."));
    ui->toolsTabs->addTab(new McpPanel(_lua->mcpSettings(), L4R::L4RConfig->mcpServer(), this), tr("MCP"));
    ui->tw_hints->hideColumn(1);
    ui->tw_hints->header()->hide();
    if(ui->tw_hints->topLevelItemCount()) ui->tw_hints->topLevelItem(0)->setExpanded(true);

    ui->le_apiurl->setText(qEnvironmentVariable("RETROSHARE_API_URL", "http://127.0.0.1:9092"));
    ui->le_apiuser->setText(qEnvironmentVariable("RETROSHARE_API_USER"));
    ui->le_apipassword->setText(qEnvironmentVariable("RETROSHARE_API_PASSWORD"));
    connect(ui->pb_apitest, &QPushButton::clicked, this, &Lua4RSWidget::testApiConnection);
    connect(ui->pb_apiexample, &QPushButton::clicked, this, &Lua4RSWidget::newApiExample);
    for(auto field : {ui->le_apiurl, ui->le_apiuser, ui->le_apipassword})
        connect(field, &QLineEdit::textChanged, this, [this]() { ui->apiStatus->setText(tr("Settings changed — click Apply & test connection.")); });
    connect(ui->pb_folder, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(_lua->getPath())));
    });
    connect(ui->pb_clearoutput, &QPushButton::clicked, this, &Lua4RSWidget::clearOutput);
    connect(ui->le_scriptfilter, &QLineEdit::textChanged, this, &Lua4RSWidget::filterScripts);
    connect(ui->tw_allscripts, &QTableWidget::currentCellChanged, this,
            [this](int row, int column, int, int) { openScript(row, column); });
    // Clicking the warning in the Access column opens the approval dialog.
    connect(ui->tw_allscripts, &QTableWidget::cellClicked, this, [this](int row, int column) {
        const QTableWidgetItem* access = ui->tw_allscripts->item(row, 2);
        const QTableWidgetItem* name = ui->tw_allscripts->item(row, 0);
        if(column != 2 || !access || !name || access->icon().isNull()) return;
        if(_activeContainer && !_draft && _activeContainer->getName() == name->text())
            QTimer::singleShot(0, this, &Lua4RSWidget::approveActiveScript);
    });
    connect(ui->le_functionfilter, &QLineEdit::textChanged, this, &Lua4RSWidget::filterFunctions);
    auto examples = new QMenu(ui->pb_example);
    examples->addAction(tr("Hello world — no setup needed"), this, [this]() {
        createScript("-- Click Run or press F5.\nprint(\"Hello from Lua4RS!\")\n", tr("My first Lua script"));
    });
    examples->addAction(tr("List friends with the JSON API"), this, &Lua4RSWidget::newApiExample);
    examples->addSeparator();
    // Translations of BundledScripts::groups() titles.
    (void)QT_TR_NOOP("Ready to use"); (void)QT_TR_NOOP("Charts"); (void)QT_TR_NOOP("Examples"); (void)QT_TR_NOOP("Trusted only");
    for(const BundledScripts::Group& group : BundledScripts::groups())
    {
        auto submenu = examples->addMenu(tr(group.title));
        submenu->setToolTipsVisible(true);
        for(const QString& name : BundledScripts::names(group.folder))
        {
            QByteArray code;
            BundledScripts::read(name, code);
            auto action = submenu->addAction(QFileInfo(name).completeBaseName(), this, [this, name]() {
                QByteArray code;
                if(!BundledScripts::read(name, code))
                {
                    QMessageBox::warning(this, tr("Example unavailable"), tr("%1 is missing in this build.").arg(name));
                    return;
                }
                createScript(QString::fromUtf8(code.constData(), code.size()), tr("Example: %1").arg(name));
            });
            QString tip = BundledScripts::summary(code);
            if(qstrcmp(group.folder, "trusted") == 0)
                tip += "\n" + tr("Needs Trusted access: save it, then approve it as Trusted.");
            action->setToolTip(tip);
        }
    }
    ui->pb_example->setMenu(examples);

    connect(ui->le_scriptname, &QLineEdit::textChanged, this, &Lua4RSWidget::markDirty);
    connect(ui->le_scriptdesc, &QLineEdit::textChanged, this, &Lua4RSWidget::markDirty);
    connect(ui->pte_luacode, &QPlainTextEdit::textChanged, this, &Lua4RSWidget::markDirty);
    connect(ui->pte_luacode, &Lua4RSTextEdit::lineMarkClicked, this, &Lua4RSWidget::applyTriggerTag);
    // Startup, shutdown and one checkable entry per event of the catalog (same
    // events the MCP agent sees), under headings. A list, not checkboxes: it
    // fits any width and scrolls.
    {
        _eventList = new QListWidget(ui->automationTab);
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
        ui->automationSettingsLayout->insertWidget(ui->automationSettingsLayout->indexOf(ui->eventLabel) + 1, _eventList, 1);
        connect(_eventList, &QListWidget::itemChanged, this, [this]() { markDirty(); });
    }
    for(auto box : ui->automationTab->findChildren<QCheckBox*>())
        connect(box, &QCheckBox::toggled, this, [this]() { markDirty(); updateEditorState(); });
    connect(ui->spb_everycount, QOverload<int>::of(&QSpinBox::valueChanged), this, &Lua4RSWidget::markDirty);
    connect(ui->dd_everyunits, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &Lua4RSWidget::markDirty);
    for(auto field : ui->automationTab->findChildren<QDateTimeEdit*>())
        connect(field, &QDateTimeEdit::dateTimeChanged, this, &Lua4RSWidget::markDirty);

    // Event triggers that are not in the catalog (old or unknown ids).
    _otherEvents = new QLabel(ui->automationTab);
    _otherEvents->setWordWrap(true);
    _removeOtherEvents = new QPushButton(tr("Remove these triggers"), ui->automationTab);
    ui->automationTabLayout->addWidget(_otherEvents);
    ui->automationTabLayout->addWidget(_removeOtherEvents, 0, Qt::AlignLeft);
    connect(_removeOtherEvents, &QPushButton::clicked, this, [this]() {
        _dropOtherEvents = true;
        _otherEvents->setText(tr("Other event triggers will be removed when you save."));
        _removeOtherEvents->hide();
        markDirty();
    });

    auto save = new QShortcut(QKeySequence::Save, this);
    connect(save, &QShortcut::activated, this, &Lua4RSWidget::on_pb_save_clicked);
    auto run = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(run, &QShortcut::activated, this, &Lua4RSWidget::on_pb_run_clicked);
    auto fresh = new QShortcut(QKeySequence::New, this);
    connect(fresh, &QShortcut::activated, this, &Lua4RSWidget::on_pb_newscript_clicked);
    registerHelpButton(ui->helpButton, tr(
        "<h2>Start with a simple script</h2><ol>"
        "<li>Choose <b>Example → Hello world</b>.</li>"
        "<li>Click <b>Run</b> (F5). Read the result in <b>Output</b>.</li>"
        "<li>Give your script a name and click <b>Save</b> (Ctrl+S).</li></ol>"
        "<p>Use <b>Automation</b> only if you want scheduled or event-driven runs. Save to apply them.</p>"
        "<p>For JSON API scripts, enable the API in RetroShare, enter its authorized credentials in the right panel, "
        "and click <b>Apply &amp; test connection</b>. Then choose <b>New API example</b>.</p>"
        "<p>Use <code>print(...)</code> or <code>rs.print(...)</code> for output. "
        "Continuous JSON API subscriptions run in the separate command-line runner.</p>") + tr(
        "<h3>What a script may do</h3>"
        "<p>Every script runs with an access level, shown in the <b>Access</b> column:</p><ul>"
        "<li><b>Read-only</b>: reads RetroShare, cannot change anything. No files, no shell, no JSON API.</li>"
        "<li><b>Write</b>: may also send chat and mail, add friends, change settings, and read mail.</li>"
        "<li><b>Trusted</b>: full Lua, files and the JSON API, like a program you installed.</li></ul>"
        "<p>Scripts you create here, also from the Example menu, get Write. Trusted needs a click on "
        "<b>Approve…</b> after saving. Everything else, including the examples installed with Lua4RS, runs "
        "read-only until you click <b>Approve…</b>. An approval belongs to the exact code: if the script "
        "changes, it runs read-only again, and Approve… shows what changed.</p>"
        "<h3>Coding agents (MCP)</h3>"
        "<p>In the <b>MCP</b> tab you can let a coding agent such as Claude Code write and test scripts. "
        "The agent never gets more than read-only access; only you approve scripts, here.</p>"), "Lua4RSWidget");
    refreshScripts();
    loadScript(nullptr);
    QTimer::singleShot(0, this, &Lua4RSWidget::checkTrustMigration);
}

void Lua4RSWidget::checkTrustMigration()
{
    LuaTrustStore& trust = _lua->trustStore();
    if(trust.migrated()) return;
    struct Pending { QString name; QString code; bool example; };
    std::vector<Pending> pending;
    {
        std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
        for(auto container : *_lua->codeList())
        {
            const auto state = trust.status(container->getName(), container->getCode()).state;
            if(state == LuaTrustStore::State::Unknown || state == LuaTrustStore::State::ChangedExample)
                pending.push_back({ container->getName(), container->getCode(),
                                    state == LuaTrustStore::State::ChangedExample });
        }
    }
    if(pending.empty()) { trust.setMigrated(); return; }

    QString list;
    for(const auto& script : pending)
        list += "<li>" + script.name.toHtmlEscaped() +
                (script.example ? " " + tr("(older or changed version of an example)") : QString()) + "</li>";
    QMessageBox box(QMessageBox::Question, tr("Approve existing scripts"), tr(
        "<p>Lua4RS now keeps an approval for every script. Scripts without one run "
        "read-only: no file or shell access, no JSON API calls and no functions that change "
        "RetroShare (for example sending chat messages).</p>"
        "<p>These scripts have no approval yet:</p><ul>%1</ul>"
        "<p>Approve them as <b>trusted</b> (full access, as before)? Only do this if you wrote "
        "or checked them yourself. To give a script less access, keep them read-only and "
        "approve it alone with <b>Approve…</b>.</p>"
        "<p>If you already answered this question before, the Lua4RS settings were reset or "
        "deleted. Unless you know why, choose <b>Keep read-only</b>.</p>").arg(list),
        QMessageBox::NoButton, this);
    QPushButton* approve = box.addButton(tr("Approve as trusted"), QMessageBox::AcceptRole);
    QPushButton* keep = box.addButton(tr("Keep read-only"), QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.exec();
    if(box.clickedButton() == approve)
        for(const auto& script : pending) trust.approve(script.name, script.code, LuaTrust::Trusted);
    trust.setMigrated();
    refreshScripts();
}

Lua4RSWidget::~Lua4RSWidget()
{
    _lua->setUi(nullptr);
    if(_draft) delete _activeContainer;
    delete ui;
}

void Lua4RSWidget::disableOutput() { _disableOutput = true; }
void Lua4RSWidget::clearOutput() { if(!_disableOutput) ui->tb_output->clear(); }
void Lua4RSWidget::appendOutput(const std::string& s) { appendOutput(QString::fromUtf8(s.c_str())); }
void Lua4RSWidget::appendOutput(const QString& s)
{
    if(!_disableOutput) { ui->tb_output->appendPlainText(s); ui->outputTabs->setCurrentWidget(ui->outputTab); }
}
void Lua4RSWidget::appendLog(const std::string& s) { appendLog(QString::fromUtf8(s.c_str())); }
void Lua4RSWidget::appendLog(const QString& s)
{
    if(_disableOutput) return;
    ui->tb_log->appendPlainText(QDateTime::currentDateTime().toString("HH:mm:ss") + "  " + s);
    if(s.startsWith("Lua error:")) { appendOutput(s); ui->runStatus->setText(tr("Script failed — see Output.")); }
}

void Lua4RSWidget::refreshScripts()
{
    std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    const QSignalBlocker blocker(ui->tw_allscripts);
    ui->tw_allscripts->setSortingEnabled(false);
    ui->tw_allscripts->setRowCount(0);
    for(auto container : *_lua->codeList())
    {
        const int row = ui->tw_allscripts->rowCount();
        ui->tw_allscripts->insertRow(row);
        const bool enabled = container->getEnabled();
        auto name = new ScriptTableItem(container->getName(), enabled, container->getName());
        const QDateTime lastRun = container->getLastRun();
        name->setToolTip(container->getDesc() + "\n" + container->getTriggerNames() +
                         (lastRun.isValid() ? "\n" + tr("Last run: %1").arg(DateTime::formatDateTime(lastRun))
                                            : QString()));
        ui->tw_allscripts->setItem(row, 0, name);
        auto status = new ScriptTableItem(enabled ? tr("On") : tr("Off"), enabled, container->getName());
        const qreal ratio = ui->tw_allscripts->devicePixelRatioF();
        QPixmap dot(qRound(16 * ratio), qRound(16 * ratio));
        dot.setDevicePixelRatio(ratio);
        dot.fill(Qt::transparent);
        {
            QPainter painter(&dot);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(enabled ? QColor("#218b46") : QColor("#808080"));
            painter.drawEllipse(QRectF(3, 3, 10, 10));
        }
        QIcon icon;
        // Keep the status colour when the row is selected.
        icon.addPixmap(dot, QIcon::Normal);
        icon.addPixmap(dot, QIcon::Selected);
        status->setIcon(icon);
        status->setToolTip(enabled ? tr("Automation enabled") : tr("Automation disabled"));
        ui->tw_allscripts->setItem(row, 1, status);

        const auto trust = _lua->trustStore().status(container->getName(), container->getCode());
        auto access = new ScriptTableItem(AccessText::label(trust.effective), enabled, container->getName(),
                                          -int(trust.effective));
        if(trust.state == LuaTrustStore::State::Modified) // lost its approval
            access->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
        access->setToolTip(AccessText::details(trust));
        ui->tw_allscripts->setItem(row, 2, access);
    }
    ui->tw_allscripts->setSortingEnabled(true);
    filterScripts(ui->le_scriptfilter->text());
    selectActiveScript();
    updatePlannedRuns();
}

void Lua4RSWidget::updatePlannedRuns()
{
    const auto planned = _lua->later().planned();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    for(int row = 0; row < ui->tw_allscripts->rowCount(); ++row)
    {
        const QTableWidgetItem* name = ui->tw_allscripts->item(row, 0);
        QTableWidgetItem* status = ui->tw_allscripts->item(row, 1);
        if(!name || !status) continue;
        LuaContainer* container = nullptr;
        const bool enabled = _lua->codeList()->itemByName(name->text(), container) && container->getEnabled();
        QString text = enabled ? tr("On") : tr("Off");
        QString tip = enabled ? tr("Automation enabled") : tr("Automation disabled");
        const auto it = planned.find(name->text());
        if(it != planned.end())
        {
            const qint64 left = qMax<qint64>(0, now.secsTo(it->second));
            const QString countdown = left < 60 ? tr("%1 s").arg(left)
                                    : left < 3600 ? tr("%1 min").arg((left + 59) / 60)
                                    : tr("%1 h").arg((left + 3599) / 3600);
            // Only the countdown: the column sizes to its contents, the dot still says on/off.
            text = countdown;
            tip += "\n" + tr("Runs again at %1 (planned by the script with rs.runLater). Right-click to cancel.")
                              .arg(DateTime::formatTime(it->second.toLocalTime().time()));
        }
        if(status->text() != text) status->setText(text);
        if(status->toolTip() != tip) status->setToolTip(tip);
    }
    if(planned.empty()) _plannedTimer->stop();
    else if(!_plannedTimer->isActive()) _plannedTimer->start();
}

void Lua4RSWidget::showScriptMenu(const QPoint& pos)
{
    const auto planned = _lua->later().planned();
    const QTableWidgetItem* item = ui->tw_allscripts->itemAt(pos);
    const QTableWidgetItem* nameItem = item ? ui->tw_allscripts->item(item->row(), 0) : nullptr;
    const QString name = nameItem ? nameItem->text() : QString();
    QMenu menu(this);
    QAction* one = menu.addAction(tr("Cancel planned run"));
    one->setEnabled(!name.isEmpty() && planned.count(name));
    QAction* all = menu.addAction(tr("Cancel all planned runs"));
    all->setEnabled(!planned.empty());
    QAction* chosen = menu.exec(ui->tw_allscripts->viewport()->mapToGlobal(pos));
    if(chosen == one) _lua->cancelRunLater(name, tr("cancelled by the user"));
    else if(chosen == all) _lua->cancelAllRunLater();
    updatePlannedRuns();
}

void Lua4RSWidget::selectActiveScript()
{
    const QSignalBlocker blocker(ui->tw_allscripts);
    ui->tw_allscripts->clearSelection();
    ui->tw_allscripts->setCurrentCell(-1, -1);
    if(!_activeContainer || _draft) return;
    for(int row = 0; row < ui->tw_allscripts->rowCount(); ++row)
        if(ui->tw_allscripts->item(row, 0)->text() == _activeContainer->getName())
        { ui->tw_allscripts->selectRow(row); break; }
}

void Lua4RSWidget::loadScript(LuaContainer* container)
{
    std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    _loading = true;
    _draftUntrusted = false;
    _activeContainer = container;
    ui->le_scriptname->setText(container ? container->getName() : QString());
    ui->le_scriptdesc->setText(container ? container->getDesc() : QString());
    ui->pte_luacode->setPlainText(container ? container->getCode() : QString());
    ui->cbx_enable->setChecked(container && container->getEnabled());
    const LuaTriggers triggers = container ? container->triggers() : LuaTriggers();
    ui->cbx_timeconstraint->setChecked(triggers.window);
    ui->tied_timefrom->setTime(triggers.windowFrom); ui->tied_timeto->setTime(triggers.windowTo);
    ui->cb_every->setChecked(triggers.every);
    ui->spb_everycount->setValue(triggers.every ? int(triggers.everyAmount) : 5);
    ui->dd_everyunits->setCurrentIndex(triggers.every && triggers.everyUnit < 5 ? int(triggers.everyUnit) : 1);
    updateTimerLastRun();
    ui->cb_once->setChecked(triggers.once);
    ui->dte_runonce->setDateTime(triggers.once ? triggers.onceAt : QDateTime::currentDateTime().addSecs(3600));
    _startupItem->setCheckState(triggers.startup ? Qt::Checked : Qt::Unchecked);
    _shutdownItem->setCheckState(triggers.shutdown ? Qt::Checked : Qt::Unchecked);
    for(const auto& item : _eventItems)
        item.second->setCheckState(triggers.eventIds.contains(item.first) ? Qt::Checked : Qt::Unchecked);
    updateOtherEvents();
    _dirty = false;
    _loading = false;
    // Stay on Canvas when clicking through scripts (dashboards).
    if(ui->editorTabs->currentWidget() != _canvas) ui->editorTabs->setCurrentWidget(ui->codeTab);
    showDrawing();
    updateAccessStatus();
    updateEditorState();
    updateTriggerMarks();
    selectActiveScript();
}

void Lua4RSWidget::updateAccessStatus()
{
    ui->runStatus->setToolTip(QString());
    if(!_activeContainer)
        ui->runStatus->setText(tr("Choose a script. Write Lua. Run and see the result."));
    else if(_draft && _draftUntrusted)
        ui->runStatus->setText(tr("Ready — F5 runs the code shown above.\nAccess: Read-only (based on a script the agent deleted)."));
    else if(_draft)
        ui->runStatus->setText(tr("Ready — F5 runs the code shown above.\nAccess: Write (new script)."));
    else
    {
        const auto trust = _lua->trustStore().status(_activeContainer->getName(), _activeContainer->getCode());
        ui->runStatus->setText(tr("Ready — F5 runs the code shown above.") + "\n" + AccessText::summary(trust));
        ui->runStatus->setToolTip(AccessText::details(trust));
    }
}

void Lua4RSWidget::approveActiveScript()
{
    if(!_activeContainer || _draft || _running) return;
    if(_dirty)
    {
        const auto choice = QMessageBox::question(this, tr("Save before approving"),
            tr("Approval applies to the saved script. Save your changes to %1 first?").arg(_activeContainer->getName()),
            QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save);
        if(choice != QMessageBox::Save || !saveScript()) return;
    }
    QString name, code;
    {
        std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
        name = _activeContainer->getName();
        code = _activeContainer->getCode();
    }
    LuaTrustStore& trust = _lua->trustStore();
    QString approvedCode;
    const bool haveApprovedCode = trust.approvedCode(name, approvedCode);
    ApprovalDialog dialog(name, code, trust.status(name, code), haveApprovedCode, approvedCode,
                          _lua->writeFunctions(), _lua->sensitiveFunctions(), this);
    if(dialog.exec() != QDialog::Accepted) return;
    // Exactly the code shown in the dialog; if the script changes later, the
    // hash no longer matches and it is sandboxed again.
    trust.approve(name, code, dialog.level());
    appendLog(tr("Approved %1 as %2").arg(name, AccessText::label(dialog.level())));
    refreshScripts();
    updateAccessStatus();
}

void Lua4RSWidget::on_pb_approve_clicked() { approveActiveScript(); }

void Lua4RSWidget::onScriptRemovedExternally(const QString& name)
{
    _drawings.erase(name);
    if(!_activeContainer || _draft || _activeContainer->getName() != name) return;
    if(!_dirty) { loadScript(nullptr); ui->runStatus->setText(tr("The agent deleted %1.").arg(name)); return; }
    // Keep the user's unsaved text: it becomes a draft that is saved as a new
    // script. It is based on agent code, so it runs read-only, not with Write like a new script.
    LuaContainer* draft = _lua->codeList()->createItem();
    draft->setEnabled(false);
    _activeContainer = draft;
    _draft = true;
    _draftUntrusted = true;
    updateEditorState();
    showDrawing();
    ui->runStatus->setText(tr("The agent deleted %1. Your unsaved version is kept — Save stores it as a new, unapproved script.").arg(name));
}

void Lua4RSWidget::onScriptChangedExternally(const QString& name)
{
    refreshScripts();
    if(!_activeContainer || _draft || _activeContainer->getName() != name) return;
    if(!_dirty)
    {
        loadScript(_activeContainer);
        ui->runStatus->setText(tr("The agent updated %1.").arg(name) + "\n" +
            AccessText::summary(_lua->trustStore().status(name, _activeContainer->getCode())));
        return;
    }
    // Ask later: the agent's request must not wait for the user.
    QTimer::singleShot(0, this, [this, name]() {
        if(!_activeContainer || _draft || !_dirty || _activeContainer->getName() != name) return;
        QMessageBox box(QMessageBox::Question, tr("Script changed by the agent"),
            tr("The agent changed %1 while you have unsaved changes.").arg(name), QMessageBox::NoButton, this);
        QPushButton* load = box.addButton(tr("Load the agent's version"), QMessageBox::DestructiveRole);
        QPushButton* keep = box.addButton(tr("Keep my version"), QMessageBox::RejectRole);
        box.setDefaultButton(keep);
        box.setInformativeText(tr("Loading discards your changes. If you keep your version, saving it replaces the agent's version."));
        box.exec();
        if(box.clickedButton() == load && _activeContainer && !_draft && _activeContainer->getName() == name)
        {
            _dirty = false;
            loadScript(_activeContainer);
        }
    });
}

void Lua4RSWidget::updateOtherEvents()
{
    _dropOtherEvents = false;
    QStringList others;
    if(_activeContainer)
        for(uint id : _activeContainer->triggers().eventIds)
            if(!_eventItems.count(id)) others << QString::number(id);
    _otherEvents->setText(tr("Also triggered by events Lua4RS no longer offers (ids %1). "
                             "They never fire; remove them.").arg(others.join(", ")));
    _otherEvents->setVisible(!others.isEmpty());
    _removeOtherEvents->setVisible(!others.isEmpty());
}

void Lua4RSWidget::updateEditorState()
{
    const bool active = _activeContainer && !_running;
    ui->le_scriptname->setEnabled(active);
    ui->le_scriptdesc->setEnabled(active);
    // The Canvas tab stays usable during a run.
    ui->codeTab->setEnabled(active);
    ui->automationTab->setEnabled(active);
    ui->pb_run->setEnabled(active);
    ui->pb_save->setEnabled(active && _dirty);
    ui->pb_save->setText(_dirty ? tr("Save *") : tr("Save"));
    ui->pb_deletescript->setEnabled(active && !_draft);
    ui->pb_approve->setEnabled(active && !_draft);
    const bool automatic = active && ui->cbx_enable->isChecked();
    _eventList->setEnabled(automatic);
    for(auto box : ui->automationTab->findChildren<QCheckBox*>())
        if(box != ui->cbx_enable) box->setEnabled(automatic);
    ui->spb_everycount->setEnabled(automatic && ui->cb_every->isChecked());
    ui->dd_everyunits->setEnabled(automatic && ui->cb_every->isChecked());
    ui->dte_runonce->setEnabled(automatic && ui->cb_once->isChecked());
    ui->tied_timefrom->setEnabled(automatic && ui->cbx_timeconstraint->isChecked());
    ui->tied_timeto->setEnabled(automatic && ui->cbx_timeconstraint->isChecked());
}

void Lua4RSWidget::showDrawing()
{
    const auto it = _activeContainer ? _drawings.find(_activeContainer->getName()) : _drawings.end();
    _canvas->setDrawing(it != _drawings.end() ? it->second : LuaDrawing());
}

void Lua4RSWidget::updateTimerLastRun()
{
    std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    const QDateTime lastRun = _activeContainer && !_draft ? _activeContainer->getTimerLastRun() : QDateTime();
    ui->lbl_everylastrun->setVisible(lastRun.isValid());
    if(!lastRun.isValid()) return;
    // Follows RetroShare's date format setting.
    ui->lbl_everylastrun->setText(tr("last run %1").arg(lastRun.date() == QDate::currentDate()
        ? DateTime::formatTime(lastRun.time()) : DateTime::formatDateTime(lastRun)));
    ui->lbl_everylastrun->setToolTip(tr("The timer last ran on %1.").arg(DateTime::formatLongDateTime(lastRun)));
}

void Lua4RSWidget::markDirty()
{
    if(_loading || !_activeContainer) return;
    _dirty = true;
    ui->runStatus->setText(tr("Unsaved changes — Run uses the editor; automatic runs use the saved script."));
    updateEditorState();
    updateTriggerMarks();
}

void Lua4RSWidget::updateTriggerMarks()
{
    QMap<int, Lua4RSTextEdit::LineMark> marks;
    using State = Lua4RSTextEdit::LineMark::State;
    const bool automatic = ui->cbx_enable->isChecked();
    const QString click = "\n" + tr("Click to set it up in the Automation tab. It takes effect when you save.");
    if(_activeContainer)
        for(const LuaTriggerTag& tag : luaTriggerTags(ui->pte_luacode->toPlainText()))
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
    ui->pte_luacode->setLineMarks(marks);
}

void Lua4RSWidget::applyTriggerTag(int line)
{
    if(!_activeContainer || _running) return;
    for(const LuaTriggerTag& tag : luaTriggerTags(ui->pte_luacode->toPlainText()))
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
        // Stay in the code: the icon shows the result, and there may be more lines to click.
        ui->runStatus->setText(wasAutomatic
            ? tr("Trigger set up in the Automation tab. Save to apply.")
            : tr("Automatic runs switched on with only this trigger. Save to apply."));
        return;
    }
}

bool Lua4RSWidget::maybeSave()
{
    if(!_dirty) return true;
    QMessageBox box(QMessageBox::Question, tr("Unsaved script"),
                    tr("Save changes to %1?").arg(ui->le_scriptname->text()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Save);
    // Qt's own text is "Close without Saving" (German: "Schließen ohne zu
    // Speichern"): wrong here (nothing closes) and cut off in some styles.
    box.button(QMessageBox::Discard)->setText(tr("Discard"));
    const int choice = box.exec();
    if(choice == QMessageBox::Cancel) return false;
    if(choice == QMessageBox::Save) return saveScript();
    if(_draft) { delete _activeContainer; _activeContainer = nullptr; _draft = false; }
    loadScript(_activeContainer);
    return true;
}

void Lua4RSWidget::createScript(const QString& code, const QString& description)
{
    if(!maybeSave()) return;
    auto draft = _lua->codeList()->createItem();
    draft->setCode(code); draft->setDesc(description); draft->setEnabled(false);
    _draft = true;
    loadScript(draft);
    markDirty();
    ui->le_scriptname->setFocus(); ui->le_scriptname->selectAll();
}

bool Lua4RSWidget::saveScript()
{
    if(!_activeContainer) return true;
    QString name = ui->le_scriptname->text().trimmed();
    if(!name.endsWith(".lua")) name += ".lua";
    if(!LuaList::isValidName(name))
    {
        QMessageBox::warning(this, tr("Choose a script name"), tr("Use a unique filename, such as my-script.lua, without folders or special filename characters."));
        return false;
    }
    {
        std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
        const QString conflict = _lua->codeList()->nameConflict(name, _activeContainer);
        if(!conflict.isEmpty())
        {
            QMessageBox::warning(this, tr("Choose a script name"),
                                 tr("%1 already exists. Names that differ only in upper and lower case count as the same name.").arg(conflict));
            return false;
        }
    }
    if(ui->cbx_enable->isChecked() && ui->cb_once->isChecked() && ui->dte_runonce->dateTime() <= QDateTime::currentDateTime())
    { QMessageBox::warning(this, tr("Check the schedule"), tr("Choose a future time for the one-time run.")); return false; }
    if(ui->cbx_enable->isChecked() && ui->cbx_timeconstraint->isChecked())
    {
        const QTime from = ui->tied_timefrom->time(), to = ui->tied_timeto->time();
        const QTime once = ui->dte_runonce->time();
        if(from >= to || (ui->cb_once->isChecked() && (once < from || once > to)))
        { QMessageBox::warning(this, tr("Check the time window"), tr("Choose an end time after the start time. A one-time run must fall inside that window.")); return false; }
    }
    if(!LuaTriggers::intervalSeconds(uint(ui->spb_everycount->value()), uint(ui->dd_everyunits->currentIndex())))
    { QMessageBox::warning(this, tr("Check the interval"), tr("Choose a shorter repeat interval.")); return false; }
    std::unique_lock<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    const QString oldName = _activeContainer->getName();
    const QString oldCode = _activeContainer->getCode();
    // A draft kept from a script the agent deleted is not the user's own code.
    const bool createdInGui = _draft && !_draftUntrusted;
    const bool wasEnabled = _activeContainer->getEnabled();
    _activeContainer->setName(name);
    _activeContainer->setDesc(ui->le_scriptdesc->text());
    _activeContainer->setCode(ui->pte_luacode->toPlainText());
    // Before saveAll: the worker may run the new code right after the unlock.
    _lua->trustStore().guiSaved(oldName, oldCode, name, _activeContainer->getCode(), createdInGui);
    _activeContainer->setEnabled(ui->cbx_enable->isChecked());
    // A planned run executes the code it was planned with; switching automation off stops it.
    if(!_draft && _activeContainer->getCode() != oldCode) _lua->cancelRunLater(oldName, tr("script saved with changes"));
    else if(!_draft && wasEnabled && !_activeContainer->getEnabled()) _lua->cancelRunLater(oldName, tr("automation switched off"));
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
    if(!_dropOtherEvents)
        for(uint id : _activeContainer->triggers().eventIds)
            if(!_eventItems.count(id)) triggers.eventIds << id;
    for(const auto& item : _eventItems)
        if(item.second->checkState() == Qt::Checked) triggers.eventIds << item.first;
    _activeContainer->setTriggers(triggers);
    // A new or renamed script never inherits sandbox globals of an older
    // script that had this name.
    bool renamed = true;
    if(!_draft && oldName != name)
    {
        renamed = _lua->codeList()->rename(oldName, name);
        _lua->store().rename(oldName, name);
        _lua->forgetScriptState(oldName);
        _lua->forgetScriptState(name);
    }
    if(oldName != name)
    {
        const auto drawing = _drawings.find(oldName);
        if(drawing != _drawings.end()) { _drawings[name] = drawing->second; _drawings.erase(oldName); }
        else _drawings.erase(name);
    }
    if(_draft) { _lua->codeList()->addItem(_activeContainer); _draft = false; _draftUntrusted = false; _lua->forgetScriptState(name); }
    QDir().mkpath(QString::fromStdString(_lua->getPath()));
    const bool saved = _lua->codeList()->saveAll() && renamed;
    scriptsLock.unlock();
    if(!saved)
    { QMessageBox::warning(this, tr("Could not save"), tr("The script could not be fully saved. Check write access to the scripts folder and try again.")); return false; }
    _dirty = false;
    { const QSignalBlocker blocker(ui->le_scriptname); ui->le_scriptname->setText(name); }
    refreshScripts(); updateEditorState(); updateOtherEvents(); updateTimerLastRun();
    ui->runStatus->setText(tr("Saved %1").arg(name));
    return true;
}

void Lua4RSWidget::on_pb_newscript_clicked() { createScript("-- Write your Lua code here.\n", QString()); }
void Lua4RSWidget::on_pb_save_clicked() { saveScript(); }
void Lua4RSWidget::on_pb_load_clicked()
{
    if(!maybeSave()) return;
    std::lock_guard<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    const QString name = _activeContainer ? _activeContainer->getName() : QString();
    _activeContainer = nullptr;
    QStringList before;
    for(auto container : *_lua->codeList()) before << container->getName();
    _lua->codeList()->loadAll();
    // Scripts deleted outside the editor lose their sandbox globals.
    for(const QString& old : before)
    {
        LuaContainer* still = nullptr;
        if(!_lua->codeList()->itemByName(old, still)) _lua->forgetScriptState(old);
    }
    LuaContainer* selected = nullptr;
    _lua->codeList()->itemByName(name, selected);
    loadScript(selected); refreshScripts();
}
void Lua4RSWidget::openScript(int row, int)
{
    if(row < 0 || !ui->tw_allscripts->item(row, 0)) return;
    const QString name = ui->tw_allscripts->item(row, 0)->text();
    if(_activeContainer && !_draft && _activeContainer->getName() == name) return;
    if(!maybeSave()) { selectActiveScript(); return; }
    LuaContainer* selected = nullptr;
    if(_lua->codeList()->itemByName(name, selected)) { _draft = false; loadScript(selected); }
}
void Lua4RSWidget::on_pb_deletescript_clicked()
{
    if(!_activeContainer || _draft) return;
    if(QMessageBox::question(this, tr("Delete script"), tr("Delete %1 from disk? This also discards any editor changes.").arg(_activeContainer->getName()),
       QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    std::unique_lock<std::recursive_mutex> scriptsLock(_lua->scriptsMutex());
    auto removed = _activeContainer;
    const QString name = removed->getName();
    loadScript(nullptr);
    // The file first: if it cannot be deleted, the script keeps everything.
    const bool deleted = _lua->codeList()->removeItemAndDelete(removed);
    if(deleted)
    {
        _lua->trustStore().remove(name);
        _lua->store().remove(name);
        _lua->forgetScriptState(name);
        _drawings.erase(name);
    }
    scriptsLock.unlock();
    if(!deleted)
    {
        QMessageBox::warning(this, tr("Could not delete file"), tr("The file of %1 could not be deleted, so the script was kept. Is it open in another program?").arg(name));
        loadScript(removed);
    }
    refreshScripts();
}
void Lua4RSWidget::on_pb_run_clicked()
{
    if(!_activeContainer || _running) return;
    _running = true; updateEditorState();
    ui->outputTabs->setCurrentWidget(ui->outputTab);
    ui->runStatus->setText(tr("Running…"));
    appendLog(tr("Run: %1").arg(ui->le_scriptname->text()));
    // Editor changes inherit the level of the stored version only if that is
    // approved; a script changed by someone else runs sandboxed even here.
    const LuaTrust trust = _draftUntrusted ? LuaTrust::SandboxReadOnly
        : _lua->trustStore().forEditor(_activeContainer->getName(), _activeContainer->getCode(), _draft);
    if(!_lua->queueManualRun(ui->pte_luacode->toPlainText(), _activeContainer->getName(), trust))
    {
        _running = false;
        ui->runStatus->setText(tr("Cannot run: Lua is busy or shutting down."));
        updateEditorState();
    }
}
void Lua4RSWidget::newApiExample()
{
    createScript("-- Apply your connection settings in the JSON API panel first.\n"
                 "-- jsonapi.call needs Trusted access: save, then Approve... as Trusted.\n"
                 "local result, err = jsonapi.call(\"/rsPeers/getFriendList\")\n"
                 "assert(result, err)\n"
                 "assert(result.retval, \"RetroShare could not list friends\")\n"
                 "print(\"Friends: \" .. #result.sslIds)\n"
                 "for _, peer in ipairs(result.sslIds) do\n    print(peer)\nend\n", tr("List friends through the JSON API"));
}
void Lua4RSWidget::filterScripts(const QString& query)
{
    for(int row = 0; row < ui->tw_allscripts->rowCount(); ++row)
        ui->tw_allscripts->setRowHidden(row, !ui->tw_allscripts->item(row, 0)->text().contains(query, Qt::CaseInsensitive));
}
void Lua4RSWidget::filterFunctions(const QString& query)
{
    for(int i = 0; i < ui->tw_hints->topLevelItemCount(); ++i)
    {
        FunctionBrowser::filter(ui->tw_hints->topLevelItem(i), query);
    }
}
void Lua4RSWidget::on_pb_pastehint_released()
{
    auto selected = ui->tw_hints->currentItem();
    if(selected) on_tw_hints_itemDoubleClicked(selected, 0);
}
void Lua4RSWidget::on_tw_hints_itemDoubleClicked(QTreeWidgetItem* item, int)
{
    if(!_activeContainer || !item || item->childCount() || item->text(1).isEmpty()) return;
    ui->editorTabs->setCurrentWidget(ui->codeTab);
    ui->pte_luacode->insertPlainText(item->text(1)); ui->pte_luacode->setFocus();
}

void Lua4RSWidget::testApiConnection()
{
    const QUrl origin(ui->le_apiurl->text().trimmed());
    if(!origin.isValid() || (origin.scheme() != "http" && origin.scheme() != "https") || origin.host().isEmpty() ||
       !origin.userInfo().isEmpty() || origin.hasQuery() || origin.hasFragment() || (!origin.path().isEmpty() && origin.path() != "/") || ui->le_apiuser->text().contains(':'))
    { ui->apiStatus->setText(tr("Enter an HTTP(S) server address without a path, and a username without a colon.")); return; }
    QString error;
    if(!_lua->configureJsonApi(origin.toString(), ui->le_apiuser->text(), ui->le_apipassword->text(), error))
    { ui->apiStatus->setText(error); return; }
    QUrl endpoint(origin); endpoint.setPath("/rsPeers/getFriendList");
    QNetworkRequest request(endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Authorization", "Basic " + (ui->le_apiuser->text() + ':' + ui->le_apipassword->text()).toUtf8().toBase64());
    auto reply = _network->post(request, "{}");
    auto timer = new QTimer(reply); timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, [reply]() { reply->setProperty("timedOut", true); reply->abort(); });
    timer->start(5000);
    ui->pb_apitest->setEnabled(false);
    for(auto field : {ui->le_apiurl, ui->le_apiuser, ui->le_apipassword}) field->setEnabled(false);
    ui->apiStatus->setText(tr("Settings applied. Testing connection…"));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonDocument result = QJsonDocument::fromJson(reply->readAll());
        if(reply->property("timedOut").toBool()) ui->apiStatus->setText(tr("Connection timed out. Check that the JSON API is enabled and the address is correct."));
        else if(status == 401 || status == 403) ui->apiStatus->setText(tr("Credentials rejected. Authorize this API user in RetroShare, then try again."));
        else if(reply->error() != QNetworkReply::NoError) ui->apiStatus->setText(tr("Could not connect: %1").arg(reply->errorString()));
        else if(status != 200 || !result.isObject() || !result.object().value("retval").toBool()) ui->apiStatus->setText(tr("Server replied, but the friend-list request failed (HTTP %1).").arg(status));
        else ui->apiStatus->setText(tr("Connected. Choose New API example, then Run."));
        ui->pb_apitest->setEnabled(true);
        for(auto field : {ui->le_apiurl, ui->le_apiuser, ui->le_apipassword}) field->setEnabled(true);
        reply->deleteLater();
    });
}
