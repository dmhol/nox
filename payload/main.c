/*
 * nox_updater.bin — Minimal bare-metal BPMP Atmosphère updater payload for Nox.
 *
 * Flow:
 *   1. Init HW, DRAM heap, landscape 1280x720 Nox UI (#1B1B1B / #1BD7C4).
 *   2. Mount microSD.
 *   3. IMMEDIATELY restore bootloader/hekate_ipl.ini from .bak (prevents bootloops
 *      even if power is lost mid-update).
 *   4. Verify switch/nox/ams_staging/.ready exists.
 *   5. Count staged files, then apply staging -> SD root via O(1) f_rename
 *      (clearing DOS RDO/HID/SYS flags first, with 512 KB copy fallback).
 *   6. Clean up switch/nox/ams_staging/ recursively.
 *   7. Reboot cleanly:
 *        - Mariko / Lite / OLED (T210B01): PMIC POWER_OFF_REBOOT (modchip boots Hekate).
 *        - Erista (T210): chainload bootloader/update.bin -> payload.bin ->
 *          atmosphere/reboot_payload.bin (fallback: POWER_OFF_REBOOT).
 */

#include <string.h>
#include <stdlib.h>

#include <bdk.h>
#include <libs/fatfs/ff.h>
#include "gfx_nox.h"

extern void pivot_stack(u32 stack_top);
extern u8 chainload_trampoline_start[];
extern u8 chainload_trampoline_end[];

#define STAGING_ROOT        "switch/nox/ams_staging"
#define STAGING_READY_FILE  "switch/nox/ams_staging/.ready"
#define HEKATE_INI_PATH     "bootloader/hekate_ipl.ini"
#define HEKATE_INI_BAK_PATH "bootloader/hekate_ipl.ini.bak"

#define MAX_PATH_LEN        512u
#define COPY_BUF_SIZE       (512u * 1024u)
#define DIR_QUEUE_CAP       512u

#define CHAINLOAD_TRAMP_ADDR 0xC0000000u
#define CHAINLOAD_DATA_ADDR  0xC0000100u
#define RCM_ENTRY_ADDR       0x40010000u
#define RCM_STACK_ADDR       0x40007000u
#define MAX_PAYLOAD_SIZE     0x30000u

/* UI layout constants (1280x720 landscape) */
#define CARD_X  160u
#define CARD_Y  180u
#define CARD_W  960u
#define CARD_H  360u
#define BAR_X   (CARD_X + 48u)
#define BAR_Y   (CARD_Y + 196u)
#define BAR_W   (CARD_W - 96u)
#define BAR_H   24u

static u8 *g_copy_buf = NULL;
static u32 g_last_bar_fill = 0xFFFFFFFFu;

static void _u32_to_str(u32 val, char *out) {
	char tmp[16];
	u32 n = 0;
	if (val == 0) {
		out[0] = '0';
		out[1] = '\0';
		return;
	}
	while (val > 0 && n < 15u) {
		tmp[n++] = (char)('0' + (val % 10u));
		val /= 10u;
	}
	for (u32 i = 0; i < n; i++) {
		out[i] = tmp[n - 1u - i];
	}
	out[n] = '\0';
}

static void _ui_draw_frame(void) {
	nox_gfx_clear(NOX_CLR_BG);
	nox_gfx_fill_rect(CARD_X, CARD_Y, CARD_W, CARD_H, NOX_CLR_CARD);
	nox_gfx_stroke_rect(CARD_X, CARD_Y, CARD_W, CARD_H, 2u, NOX_CLR_BORDER);

	/* Cyan top accent bar */
	nox_gfx_fill_rect(CARD_X, CARD_Y, CARD_W, 4u, NOX_CLR_ACCENT);

	/* Header: "nox" in white + "updater" in cyan */
	nox_gfx_draw_text(CARD_X + 48u, CARD_Y + 38u, 4u, NOX_CLR_TEXT,   NOX_CLR_CARD, true, "nox");
	nox_gfx_draw_text(CARD_X + 160u, CARD_Y + 46u, 3u, NOX_CLR_ACCENT, NOX_CLR_CARD, true, "updater");

	/* Divider */
	nox_gfx_fill_rect(CARD_X + 48u, CARD_Y + 94u, CARD_W - 96u, 2u, NOX_CLR_BORDER);

	/* Progress bar frame */
	nox_gfx_fill_rect(BAR_X, BAR_Y, BAR_W, BAR_H, NOX_CLR_TRACK);
	nox_gfx_stroke_rect(BAR_X, BAR_Y, BAR_W, BAR_H, 2u, NOX_CLR_BORDER);
	g_last_bar_fill = 0u;
}

static void _ui_set_status(const char *msg, u32 color) {
	nox_gfx_draw_text_trunc(CARD_X + 48u, CARD_Y + 124u, 2u, 52u, color, NOX_CLR_CARD, msg);
}

static void _ui_set_detail(const char *msg, u32 color) {
	nox_gfx_draw_text_trunc(CARD_X + 48u, CARD_Y + 158u, 2u, 54u, color, NOX_CLR_CARD, msg);
}

static void _ui_set_progress(u32 done, u32 total) {
	u32 inner_w = BAR_W - 4u;
	u32 fill = 0u;
	u32 pct = 0u;
	if (total > 0u) {
		if (done > total) done = total;
		fill = (done * inner_w) / total;
		pct  = (done * 100u) / total;
	}

	if (fill != g_last_bar_fill) {
		if (fill > g_last_bar_fill) {
			nox_gfx_fill_rect(BAR_X + 2u + g_last_bar_fill, BAR_Y + 2u,
			                  fill - g_last_bar_fill, BAR_H - 4u, NOX_CLR_ACCENT);
		} else {
			nox_gfx_fill_rect(BAR_X + 2u, BAR_Y + 2u, inner_w, BAR_H - 4u, NOX_CLR_TRACK);
			if (fill > 0u) {
				nox_gfx_fill_rect(BAR_X + 2u, BAR_Y + 2u, fill, BAR_H - 4u, NOX_CLR_ACCENT);
			}
		}
		g_last_bar_fill = fill;
	}

	char line[64];
	char n1[16], n2[16], np[16];
	_u32_to_str(done, n1);
	_u32_to_str(total, n2);
	_u32_to_str(pct, np);

	char *p = line;
	const char *s;
	for (s = n1; *s; s++) *p++ = *s;
	*p++ = ' '; *p++ = '/'; *p++ = ' ';
	for (s = n2; *s; s++) *p++ = *s;
	*p++ = ' '; *p++ = 'f'; *p++ = 'i'; *p++ = 'l'; *p++ = 'e'; *p++ = 's';
	*p++ = ' '; *p++ = '(';
	for (s = np; *s; s++) *p++ = *s;
	*p++ = '%'; *p++ = ')';
	*p = '\0';

	nox_gfx_draw_text_trunc(CARD_X + 48u, CARD_Y + 240u, 2u, 48u, NOX_CLR_MUTED, NOX_CLR_CARD, line);
}

static void _ui_set_footer(const char *msg, u32 color) {
	nox_gfx_draw_text_trunc(CARD_X + 48u, CARD_Y + 300u, 2u, 52u, color, NOX_CLR_CARD, msg);
}

static bool _str_ieq(const char *a, const char *b) {
	while (*a && *b) {
		char ca = *a++;
		char cb = *b++;
		if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
		if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
		if (ca != cb) return false;
	}
	return *a == '\0' && *b == '\0';
}

static bool _join_path(char *dst, u32 cap, const char *a, const char *b) {
	u32 la = strlen(a);
	u32 lb = strlen(b);
	bool need_sep = (la > 0u && a[la - 1u] != '/');
	u32 total = la + (need_sep ? 1u : 0u) + lb;
	if (total + 1u > cap) return false;
	memcpy(dst, a, la);
	u32 pos = la;
	if (need_sep) dst[pos++] = '/';
	memcpy(dst + pos, b, lb);
	dst[total] = '\0';
	return true;
}

static FRESULT _copy_file_buffered(const char *src, const char *dst) {
	FIL fin, fout;
	FRESULT fr = f_open(&fin, src, FA_READ);
	if (fr != FR_OK) return fr;

	f_chmod(dst, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
	f_unlink(dst);

	fr = f_open(&fout, dst, FA_CREATE_ALWAYS | FA_WRITE);
	if (fr != FR_OK) {
		f_close(&fin);
		return fr;
	}

	UINT br = 0, bw = 0;
	for (;;) {
		fr = f_read(&fin, g_copy_buf, COPY_BUF_SIZE, &br);
		if (fr != FR_OK) break;
		if (br == 0u) break;
		fr = f_write(&fout, g_copy_buf, br, &bw);
		if (fr != FR_OK || bw != br) {
			if (fr == FR_OK) fr = FR_DISK_ERR;
			break;
		}
	}

	FRESULT fr_sync = f_sync(&fout);
	f_close(&fout);
	f_close(&fin);
	return (fr != FR_OK) ? fr : fr_sync;
}

static FRESULT _move_file_overwrite(const char *src, const char *dst) {
	/* Clear read-only / system / hidden flags on destination so unlink succeeds */
	f_chmod(dst, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
	f_unlink(dst);

	FRESULT fr = f_rename(src, dst);
	if (fr == FR_OK) {
		return FR_OK;
	}

	/* Fallback to buffered copy + unlink */
	fr = _copy_file_buffered(src, dst);
	if (fr == FR_OK) {
		f_chmod(src, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
		f_unlink(src);
	}
	return fr;
}

/* Immediately restore bootloader/hekate_ipl.ini from .bak before touching anything else */
static bool _restore_hekate_ini(void) {
	FILINFO fno;
	if (f_stat(HEKATE_INI_BAK_PATH, &fno) != FR_OK || fno.fsize == 0u) {
		return false;
	}
	return _move_file_overwrite(HEKATE_INI_BAK_PATH, HEKATE_INI_PATH) == FR_OK;
}

/* Iterative BFS/DFS directory stack allocated in DRAM heap (zero recursion stack risk) */
typedef struct {
	char **items;
	u32 count;
	u32 cap;
} path_list_t;

static bool _plist_init(path_list_t *pl, u32 cap) {
	pl->items = (char **)malloc(cap * sizeof(char *));
	pl->count = 0u;
	pl->cap   = pl->items ? cap : 0u;
	return pl->items != NULL;
}

static bool _plist_push(path_list_t *pl, const char *path) {
	if (pl->count >= pl->cap) {
		u32 new_cap = pl->cap * 2u;
		char **grown = (char **)malloc(new_cap * sizeof(char *));
		if (!grown) return false;
		memcpy(grown, pl->items, pl->count * sizeof(char *));
		free(pl->items);
		pl->items = grown;
		pl->cap = new_cap;
	}
	u32 len = strlen(path);
	char *copy = (char *)malloc(len + 1u);
	if (!copy) return false;
	memcpy(copy, path, len + 1u);
	pl->items[pl->count++] = copy;
	return true;
}

static void _plist_free(path_list_t *pl) {
	if (!pl->items) return;
	for (u32 i = 0; i < pl->count; i++) {
		free(pl->items[i]);
	}
	free(pl->items);
	pl->items = NULL;
	pl->count = 0u;
	pl->cap   = 0u;
}

static u32 _count_staged_files(void) {
	path_list_t dirs;
	if (!_plist_init(&dirs, DIR_QUEUE_CAP)) return 0u;
	_plist_push(&dirs, "");

	u32 file_count = 0u;
	DIR dir;
	FILINFO fno;
	char src_dir[MAX_PATH_LEN];
	char child_rel[MAX_PATH_LEN];

	for (u32 i = 0; i < dirs.count; i++) {
		const char *rel = dirs.items[i];
		if (rel[0] == '\0') {
			strcpy(src_dir, STAGING_ROOT);
		} else {
			if (!_join_path(src_dir, sizeof(src_dir), STAGING_ROOT, rel)) continue;
		}

		if (f_opendir(&dir, src_dir) != FR_OK) continue;
		for (;;) {
			if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == '\0') break;
			if (rel[0] == '\0' && strcmp(fno.fname, ".ready") == 0) continue;

			if (fno.fattrib & AM_DIR) {
				if (rel[0] == '\0') {
					if (strlen(fno.fname) < sizeof(child_rel)) {
						strcpy(child_rel, fno.fname);
						_plist_push(&dirs, child_rel);
					}
				} else if (_join_path(child_rel, sizeof(child_rel), rel, fno.fname)) {
					_plist_push(&dirs, child_rel);
				}
			} else {
				file_count++;
			}
		}
		f_closedir(&dir);
	}

	_plist_free(&dirs);
	return file_count;
}

static FRESULT _apply_staged_files(u32 total_files, u32 *out_done, char *err_path, u32 err_cap) {
	path_list_t dirs;
	if (!_plist_init(&dirs, DIR_QUEUE_CAP)) return FR_NOT_ENOUGH_CORE;
	_plist_push(&dirs, "");

	DIR dir;
	FILINFO fno;
	char src_dir[MAX_PATH_LEN];
	char child_rel[MAX_PATH_LEN];
	char src_file[MAX_PATH_LEN];
	FRESULT final_res = FR_OK;
	u32 done = 0u;

	for (u32 i = 0; i < dirs.count && final_res == FR_OK; i++) {
		const char *rel = dirs.items[i];
		if (rel[0] == '\0') {
			strcpy(src_dir, STAGING_ROOT);
		} else {
			if (!_join_path(src_dir, sizeof(src_dir), STAGING_ROOT, rel)) continue;
			/* Ensure destination directory exists on SD root */
			FRESULT mk = f_mkdir(rel);
			if (mk != FR_OK && mk != FR_EXIST) {
				final_res = mk;
				strncpy(err_path, rel, err_cap - 1u);
				err_path[err_cap - 1u] = '\0';
				break;
			}
		}

		if (f_opendir(&dir, src_dir) != FR_OK) continue;
		for (;;) {
			if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == '\0') break;
			if (rel[0] == '\0' && strcmp(fno.fname, ".ready") == 0) continue;

			if (rel[0] == '\0') {
				if (strlen(fno.fname) >= sizeof(child_rel)) continue;
				strcpy(child_rel, fno.fname);
			} else {
				if (!_join_path(child_rel, sizeof(child_rel), rel, fno.fname)) continue;
			}

			if (fno.fattrib & AM_DIR) {
				_plist_push(&dirs, child_rel);
			} else {
				if (!_join_path(src_file, sizeof(src_file), STAGING_ROOT, child_rel)) continue;

				/* Extra safety: never overwrite bootloader/hekate_ipl.ini if it already exists */
				if (_str_ieq(child_rel, HEKATE_INI_PATH)) {
					FILINFO existing;
					if (f_stat(HEKATE_INI_PATH, &existing) == FR_OK) {
						f_chmod(src_file, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
						f_unlink(src_file);
						done++;
						_ui_set_progress(done, total_files);
						continue;
					}
				}

				_ui_set_detail(child_rel, NOX_CLR_MUTED);
				FRESULT mv = _move_file_overwrite(src_file, child_rel);
				if (mv != FR_OK) {
					final_res = mv;
					strncpy(err_path, child_rel, err_cap - 1u);
					err_path[err_cap - 1u] = '\0';
					break;
				}
				done++;
				_ui_set_progress(done, total_files);
			}
		}
		f_closedir(&dir);
	}

	/* Remove staging marker and empty staging directories bottom-up */
	if (final_res == FR_OK) {
		f_chmod(STAGING_READY_FILE, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
		f_unlink(STAGING_READY_FILE);
		for (u32 i = dirs.count; i > 0u; i--) {
			const char *rel = dirs.items[i - 1u];
			if (rel[0] == '\0') {
				f_chmod(STAGING_ROOT, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
				f_unlink(STAGING_ROOT);
			} else if (_join_path(src_dir, sizeof(src_dir), STAGING_ROOT, rel)) {
				f_chmod(src_dir, 0, AM_RDO | AM_ARC | AM_SYS | AM_HID);
				f_unlink(src_dir);
			}
		}
	}

	_plist_free(&dirs);
	*out_done = done;
	return final_res;
}

static bool _try_erista_chainload(const char *path) {
	u32 size = 0u;
	void *buf = sd_file_read(path, &size);
	if (!buf || size == 0u || size > MAX_PAYLOAD_SIZE) {
		free(buf);
		return false;
	}

	u32 aligned_size = ALIGN(size, 0x10u);
	memcpy((void *)CHAINLOAD_DATA_ADDR, buf, size);
	if (aligned_size > size) {
		memset((u8 *)CHAINLOAD_DATA_ADDR + size, 0, aligned_size - size);
	}
	free(buf);

	u32 tramp_sz = (u32)(chainload_trampoline_end - chainload_trampoline_start);
	memcpy((void *)CHAINLOAD_TRAMP_ADDR, chainload_trampoline_start, tramp_sz);

	sd_end();
	hw_deinit(false);

	void (*tramp)(u32 src, u32 dst, u32 sz, u32 stack) =
		(void (*)(u32, u32, u32, u32))CHAINLOAD_TRAMP_ADDR;
	tramp(CHAINLOAD_DATA_ADDR, RCM_ENTRY_ADDR, aligned_size, RCM_STACK_ADDR);

	while (true) bpmp_halt();
	return true;
}

static void _finish_and_reboot(void) {
	bool is_mariko = (hw_get_chip_id() == GP_HIDREV_MAJOR_T210B01);

	/*
	 * Mariko / Lite / OLED: full PMIC power-cycle reboot avoids 0xf00 kernel panic
	 * and lets the modchip cleanly boot payload.bin (Hekate) -> restored hekate_ipl.ini.
	 */
	if (is_mariko) {
		power_set_state(POWER_OFF_REBOOT);
	}

	/* Erista: chainload Hekate directly so softmod users need no dongle/PC */
	_try_erista_chainload("bootloader/update.bin");
	_try_erista_chainload("payload.bin");
	_try_erista_chainload("atmosphere/reboot_payload.bin");

	/* Final fallback */
	power_set_state(POWER_OFF_REBOOT);
}

static void _wait_for_button_or_timeout(u32 timeout_ms) {
	u32 elapsed = 0u;
	/* Wait until any already-held button is released */
	while (btn_read() != 0u && elapsed < 1000u) {
		msleep(20);
		elapsed += 20u;
	}
	elapsed = 0u;
	while (elapsed < timeout_ms) {
		if (btn_read() != 0u) break;
		msleep(20);
		elapsed += 20u;
	}
}

void ipl_main(void) {
	hw_init();
	pivot_stack(IPL_LOAD_ADDR);
	heap_init((void *)IPL_HEAP_START);

	display_init();
	bool is_mariko = (hw_get_chip_id() == GP_HIDREV_MAJOR_T210B01);
	bpmp_clk_rate_set(is_mariko ? BPMP_CLK_DEFAULT_BOOST : BPMP_CLK_LOWER_BOOST);

	u32 *fb = display_init_window_a_pitch();
	nox_gfx_init(fb);
	_ui_draw_frame();
	_ui_set_status("Mounting microSD...", NOX_CLR_TEXT);

	display_backlight_pwm_init();
	display_backlight_brightness(100, 1000);

	g_copy_buf = (u8 *)malloc(COPY_BUF_SIZE);

	if (sd_mount()) {
		_ui_set_status("Failed to mount microSD!", NOX_CLR_ERROR);
		_ui_set_detail("Check microSD card and try again.", NOX_CLR_MUTED);
		_ui_set_footer("Press any button to reboot (or wait 6s)...", NOX_CLR_WARN);
		_wait_for_button_or_timeout(6000u);
		power_set_state(POWER_OFF_REBOOT);
	}

	/* STEP 1: Restore original hekate_ipl.ini immediately so bootloops are impossible */
	_ui_set_status("Restoring Hekate boot config...", NOX_CLR_TEXT);
	_restore_hekate_ini();

	/* STEP 2: Verify staged update marker */
	FILINFO ready_info;
	if (f_stat(STAGING_READY_FILE, &ready_info) != FR_OK) {
		_ui_set_status("No staged Atmosphere update found.", NOX_CLR_WARN);
		_ui_set_detail("Hekate config restored. Returning to bootloader...", NOX_CLR_MUTED);
		_ui_set_footer("Rebooting...", NOX_CLR_ACCENT);
		msleep(1500);
		_finish_and_reboot();
	}

	/* STEP 3: Count staged files */
	_ui_set_status("Scanning staged Atmosphere files...", NOX_CLR_TEXT);
	u32 total_files = _count_staged_files();
	_ui_set_progress(0u, total_files);

	/* STEP 4: Apply staging -> SD root */
	_ui_set_status("Installing Atmosphere...", NOX_CLR_TEXT);
	u32 done_files = 0u;
	char err_path[MAX_PATH_LEN];
	err_path[0] = '\0';

	FRESULT fr = _apply_staged_files(total_files, &done_files, err_path, sizeof(err_path));
	if (fr != FR_OK) {
		char err_msg[64];
		char code_str[16];
		_u32_to_str((u32)fr, code_str);
		strcpy(err_msg, "Install failed (FatFs error ");
		strcat(err_msg, code_str);
		strcat(err_msg, ")");
		_ui_set_status(err_msg, NOX_CLR_ERROR);
		_ui_set_detail(err_path[0] ? err_path : "Unable to write file", NOX_CLR_MUTED);
		_ui_set_footer("Hekate config restored. Press button to reboot...", NOX_CLR_WARN);
		_wait_for_button_or_timeout(8000u);
		_finish_and_reboot();
	}

	_ui_set_progress(total_files, total_files);
	_ui_set_status("Atmosphere updated!", NOX_CLR_ACCENT);
	_ui_set_detail("All files installed cleanly.", NOX_CLR_TEXT);
	_ui_set_footer("Rebooting...", NOX_CLR_MUTED);
	msleep(700);

	_finish_and_reboot();
}
