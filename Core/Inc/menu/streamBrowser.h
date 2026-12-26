/*
 * streamBrowser.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * The file of a voice with the engine stream from a list: "back...", the folders, the files. It takes the
 * place of the edit mode of this setting. Nothing changes until a file is clicked.
 */
#ifndef STREAMBROWSER_H_
#define STREAMBROWSER_H_

#include <stdint.h>

/** this parameter is the file number of a stream */
uint8_t streamBrowser_isFor(const uint16_t par);
/** shows the folder of the current file, the cursor is on it */
void streamBrowser_open(const uint16_t par);
void streamBrowser_encoder(const int8_t inc);
/** opens the folder or takes the file under the cursor. returns 1 when the list closes */
uint8_t streamBrowser_click(void);
void streamBrowser_repaint(char lines[2][17]);

#endif /* STREAMBROWSER_H_ */
