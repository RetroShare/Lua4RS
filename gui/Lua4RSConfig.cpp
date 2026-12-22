#include <util/misc.h>

#include "ui_Lua4RSConfig.h"
#include "Lua4RSConfig.h"
#include "interface/L4RInterface.h"

Lua4RSConfig::Lua4RSConfig(QWidget *parent) :
    ConfigPage(parent),
    ui(new Ui::Lua4RSConfig)
{
    ui->setupUi(this);

    connect(ui->sb_startupDelay, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int seconds) {
        L4R::L4RConfig->setSecondsToStarUpEvent(uint(seconds));
    });
}

Lua4RSConfig::~Lua4RSConfig()
{
    delete ui;
}

void Lua4RSConfig::load()
{
    whileBlocking(ui->sb_startupDelay)->setValue(int(L4R::L4RConfig->getSecondsToStarUpEvent()));
}

QString Lua4RSConfig::helpText() const
{
    return tr("<h1>Lua4RS</h1>"
              "<p>Lua4RS runs Lua scripts inside RetroShare. Write and test them in the Lua4RS window.</p>"
              "<p><b>Startup trigger</b>: scripts with the trigger <i>When RetroShare starts</i> run this many "
              "seconds after RetroShare has started. A change takes effect at the next start.</p>"
              "<p>Timers, events and the other triggers are set per script in the <b>Automation</b> tab. "
              "What a script may do is shown in the <b>Access</b> column and changed with <b>Approve…</b>. "
              "The endpoint for coding agents is in the <b>MCP</b> tab.</p>");
}
