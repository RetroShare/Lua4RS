#pragma once
#include <map>

#include <QMap>
#include <QWidget>

#include "Lua/LuaContainer.h"
#include "gui/Lua4RSTextEdit.h"

namespace Ui { class AutomationTab; }
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

// The Automation tab: when a script runs on its own. Only edits the settings;
// knows neither the script nor RetroShare (test: tests/automation).
class AutomationTab : public QWidget
{
    Q_OBJECT
public:
    explicit AutomationTab(QWidget* parent = nullptr);
    ~AutomationTab();

    // Shows these settings; does not emit changed().
    void load(bool enabled, const LuaTriggers& triggers);
    bool automatic() const; // "Enable automatic runs"
    LuaTriggers triggers() const;

    // Why the settings cannot be saved; an empty title if they can.
    struct Problem { QString title; QString text; };
    Problem problem() const;
    // The settings were stored: triggers removed with the button are gone.
    void saved();

    // Next to the repeat timer; hidden if empty.
    void setLastRun(const QString& text, const QString& tip);

    // Icons for the "-- @trigger" lines of the code, compared with this tab.
    QMap<int, Lua4RSTextEdit::LineMark> triggerMarks(const QString& code) const;
    // Sets up the trigger suggested in this line, and only that one. Returns a
    // message for the user, empty if there is no valid suggestion.
    QString applySuggestion(const QString& code, int line);

signals:
    void changed(); // by the user or applySuggestion

private:
    void fillEventList();
    void updateEnabled();
    void updateOtherEvents();
    void notifyChanged();

    Ui::AutomationTab* ui;
    bool _loading = false;
    QListWidget* _eventList = nullptr;       // startup, shutdown and the events of the catalog, checkable
    QListWidgetItem* _startupItem = nullptr; // stored as their own triggers, not as event ids
    QListWidgetItem* _shutdownItem = nullptr;
    std::map<uint, QListWidgetItem*> _eventItems; // event id -> entry
    QList<uint> _otherIds;                   // event triggers that are not in the catalog (old or unknown ids)
    bool _dropOtherEvents = false;
    QLabel* _otherEvents = nullptr;
    QPushButton* _removeOtherEvents = nullptr;
};
