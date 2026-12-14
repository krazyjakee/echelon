#pragma once

namespace echelon::instances {
// Number this copy among running Echelon processes, starting at 1. Later
// copies avoid the game's fixed UDP ports.
int claim();
int slot();
// Conviction refuses to start while another copy holds its named semaphore.
bool allow_multiple();
}
