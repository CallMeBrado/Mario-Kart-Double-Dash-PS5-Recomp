/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* Only the guest's player-count menu refreshes this snapshot. The UI
 * reads it using native driver IDs 1..20 and kart IDs 0..20 as bit indices. */
void net_refresh_unlocks(void);
unsigned net_driver_mask(void);
unsigned net_kart_mask(void);

#ifdef __cplusplus
}
#endif
