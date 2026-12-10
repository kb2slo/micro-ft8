#pragma once

// The partition table on flash, brought to the one this build carries (docs/architecture/main_board.md,
// Flash layout): the one change made over the air is `storage` taking more of the flash after it.

// First thing at boot, before storage mounts and before any other task runs. When the table on flash is the
// carried one but for a smaller `storage` and this image is kept, writes the carried table and restarts.
// An image still on trial waits (flash_table_update_waiting()), so one that rolls back has changed nothing.
void flash_table_update_at_boot();

// The table waits for this image to be kept: once it is, a restart writes it.
bool flash_table_update_waiting();
