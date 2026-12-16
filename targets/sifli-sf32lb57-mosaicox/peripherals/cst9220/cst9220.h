/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __TOUCH_CST9220_H__
#define __TOUCH_CST9220_H__

/*
 * Coordinate transform for the panel mounting.  Current display pipeline is
 * the panel default orientation, so no touch swap or mirror is applied.
 */
#ifndef CST9220_SWAP_XY
    #define CST9220_SWAP_XY     0
#endif

#ifndef CST9220_MIRROR_X
    #define CST9220_MIRROR_X    1
#endif

#ifndef CST9220_MIRROR_Y
    #define CST9220_MIRROR_Y    1
#endif

#endif /* __TOUCH_CST9220_H__ */
