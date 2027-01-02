// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

/* Icons & artwork */
#define IDI_APP_ICON         101
#define IDB_INSTALLER_BANNER 102

/* Shared UI strings */
#define IDS_BTN_INSTALL                 1001
#define IDS_BTN_UPDATE                  1002
#define IDS_BTN_INSTALLING              1003
#define IDS_BTN_UNINSTALL               1004
#define IDS_BTN_REMOVING                1005
#define IDS_BTN_BROWSE                  1006
#define IDS_BTN_CANCEL                  1007
#define IDS_BTN_CANCELLING              1008
#define IDS_BTN_FINISH                  1009
#define IDS_BTN_BACK                    1010
#define IDS_BTN_CLOSE                   1011
#define IDS_BROWSE_TITLE                1012
#define IDS_ERR_UNKNOWN                 1013
#define IDS_ERR_BROWSE_FAILED           1014
#define IDS_ERR_ELEVATE_FAILED          1015
#define IDS_ERR_ELEVATE_MISSING_UNINST  1016

/* Installer window strings */
#define IDS_INST_WINDOW_TITLE           1100
#define IDS_INST_TITLE_INSTALL          1101
#define IDS_INST_TITLE_UPDATE           1102
#define IDS_INST_SUBTITLE_FRESH         1103
#define IDS_INST_SUBTITLE_UPDATE_VER    1104
#define IDS_INST_SUBTITLE_UPDATE        1105
#define IDS_INST_SUBTITLE_LEGACY        1106
#define IDS_INST_SCOPE_HEADER           1107
#define IDS_INST_SCOPE_USER_ACCESS      1108
#define IDS_INST_SCOPE_USER_LABEL       1109
#define IDS_INST_SCOPE_MACHINE_ACCESS   1110
#define IDS_INST_SCOPE_MACHINE_LABEL    1111
#define IDS_INST_OTHER_MACHINE_NOTE     1112
#define IDS_INST_OTHER_USER_NOTE        1113
#define IDS_INST_DIR_HEADER             1114
#define IDS_INST_SHORTCUTS_HEADER       1115
#define IDS_INST_SHORTCUT_STARTMENU     1116
#define IDS_INST_SHORTCUT_DESKTOP       1117
#define IDS_INST_REQUIRED_SPACE         1118
#define IDS_INST_LAUNCH_APP             1119
#define IDS_INST_DESTINATION            1120
#define IDS_INST_PREPARING              1121
#define IDS_INST_CLOSE_RUNNING_PROMPT   1122
#define IDS_INST_WORKER_FAILED          1123
#define IDS_INST_DONE_INSTALLED         1124
#define IDS_INST_DONE_UPDATED           1125
#define IDS_INST_DONE_DETAIL            1126
#define IDS_INST_DONE_STALE             1127
#define IDS_INST_FAILED_TITLE           1128

/* Directory awareness strings */
#define IDS_DIR_EMPTY_PATH              1200
#define IDS_DIR_FORBIDDEN               1201
#define IDS_DIR_IS_FILE                 1202
#define IDS_DIR_NO_SPACE                1203
#define IDS_DIR_EXISTING_MANIFEST       1204
#define IDS_DIR_PORTABLE_PRESERVED      1205
#define IDS_DIR_USER_FILES_PRESERVED    1206
#define IDS_DIR_LEGACY_DETECTED         1207
#define IDS_DIR_UNTRACKED_WARN          1208
#define IDS_DIR_UNTRACKED_SAMPLES       1209
#define IDS_DIR_UNTRACKED_TAIL          1210
#define IDS_DIR_EMPTY_READY             1211
#define IDS_DIR_NEW_FOLDER              1212
#define IDS_DIR_FREE_SPACE              1213
#define IDS_DIR_RUNNING_NOTICE          1214
#define IDS_DIR_INVALID_PATH            1215
#define IDS_DIR_DRIVE_MISSING           1216
#define IDS_DIR_REPARSE_POINT           1217

/* Uninstaller window strings */
#define IDS_UNINST_WINDOW_TITLE         1300
#define IDS_UNINST_SUBTITLE_USER        1301
#define IDS_UNINST_SUBTITLE_MACHINE     1302
#define IDS_UNINST_SUBTITLE_WITH_VER    1303
#define IDS_UNINST_PATH_HEADER          1304
#define IDS_UNINST_SUMMARY_MANIFEST     1305
#define IDS_UNINST_SUMMARY_PORTABLE     1306
#define IDS_UNINST_SUMMARY_EXTRA        1307
#define IDS_UNINST_SUMMARY_LEGACY       1308
#define IDS_UNINST_REMOVE_DATA          1309
#define IDS_UNINST_REMOVE_DATA_WARN     1310
#define IDS_UNINST_CLOSE_RUNNING_PROMPT 1311
#define IDS_UNINST_REMOVING_FILES       1312
#define IDS_UNINST_WORKER_FAILED        1313
#define IDS_UNINST_DIR_NOT_FOUND        1314
#define IDS_UNINST_STAGE_FAILED         1315
#define IDS_UNINST_START_WORKER_FAILED  1316
#define IDS_UNINST_DONE_TITLE           1317
#define IDS_UNINST_DONE_FILES           1318
#define IDS_UNINST_DONE_FILES_SHORTCUTS 1319
#define IDS_UNINST_DONE_KEPT_FILES      1320
#define IDS_UNINST_DONE_DATA_DELETED    1321
#define IDS_UNINST_FAILED_TITLE         1322

/* Engine progress strings */
#define IDS_PROG_PREPARE_DIR            1400
#define IDS_PROG_CLOSE_RUNNING          1401
#define IDS_PROG_EXTRACT_FILE           1402
#define IDS_PROG_FINALIZE_EXTRACT       1403
#define IDS_PROG_CLEAN_OBSOLETE         1404
#define IDS_PROG_CLEAN_LEGACY           1405
#define IDS_PROG_CREATE_SHORTCUTS       1406
#define IDS_PROG_WRITE_MANIFEST         1407
#define IDS_PROG_REGISTER               1408
#define IDS_PROG_INSTALL_DONE           1409
#define IDS_PROG_CHECK_RUNNING          1410
#define IDS_PROG_REMOVE_FILE            1411
#define IDS_PROG_REMOVE_SHORTCUTS       1412
#define IDS_PROG_REMOVE_REGISTRY        1413
#define IDS_PROG_REMOVE_USER_DATA       1414
#define IDS_PROG_UNINSTALL_DONE         1415
#define IDS_ERR_INSTALL_CANCELLED       1416
#define IDS_ERR_UNINSTALL_CANCELLED     1417
#define IDS_ERR_STILL_RUNNING           1418
