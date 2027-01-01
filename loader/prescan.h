#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Disk-scan of patterns.h against the installed CS2 files.
// Writes C:\larphop\prescan.log and prescan_netvars.txt. The window does not show those lines.
// Returns 0 when client.dll was read. Non-zero when the game folder or client.dll is missing.
// Does not inject. summary may be null.
int chadware_prescan(std::string* summary);

// The window reads this. 0 idle, 1 checking the install, 2 reading files, 3 updates,
// 4 opening the game, 5 waiting for it, 6 connecting, 7 ready,
// 8 no install, 9 files unreadable, 10 could not connect.
int chadware_stage();

void chadware_copy_status(std::string& out);

// Asks the running scan/wait to return. The caller still has to join the thread.
void chadware_cancel_job();

// Replaces the module bytes held for the next connect. The previous buffer is wiped.
// chadware_scan_and_inject consumes them. A DLL sitting next to the exe is ignored.
void chadware_set_module(std::vector<std::uint8_t> bytes);

// Disk scan, then a manual map of the bytes from chadware_set_module into the game.
// The bytes are never written to a file. launch_game starts CS2 through Steam when it is not running.
// Returns 0 on success, 1 when the scan or the module is missing, 2 when the process never maps, 3 when connect fails.
int chadware_scan_and_inject(bool launch_game);