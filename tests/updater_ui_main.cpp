// The launcher without the game, for the manual updater test (tools/test.ps1 -UpdaterUI).
#include "core/log.h"
#include "core/paths.h"
#include "launcher/launcher_entry.h"

int main(int, char**) {
    sk::Log().Open("stonekeep", sk::LogsDir());
    sk::Log().SetDetailed(true);
    if (sk::UndoingInterruptedUpdate()) return 0;
    const sk::LauncherResult result = sk::RunLauncher();
    sk::Log().Info(result.play ? "updater test: this program has no game to play" : "launcher closed");
    return result.failed ? 1 : 0;
}
