// Exercise the real executable import hook with deterministic IMM responses.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include <assert.h>
#include <stdio.h>

static HKL layout = (HKL)(ULONG_PTR)0x04120412;
static HIMC active_context = (HIMC)(ULONG_PTR)1;
static LONG composition_bytes = 2;
static LONG native_cursor = 0;
static HKL WINAPI test_layout(DWORD thread) { (void)thread; return layout; }
static HIMC WINAPI test_context(HWND hwnd) { (void)hwnd; return active_context; }
static BOOL WINAPI test_release(HWND hwnd, HIMC context) { (void)hwnd; (void)context; return TRUE; }

#define GetKeyboardLayout test_layout
#define ImmGetContext test_context
#define ImmReleaseContext test_release
#include "../src/ime_caret.h"
#undef GetKeyboardLayout
#undef ImmGetContext
#undef ImmReleaseContext

static LONG WINAPI test_query(HIMC context, DWORD index, LPVOID buffer, DWORD size) {
	(void)context;
	if (index == GCS_COMPSTR) {
		if (buffer && size >= sizeof(WCHAR)) *(WCHAR *)buffer = 0xAC00;
		return composition_bytes;
	}
	if (index == GCS_CURSORPOS) return native_cursor;
	return -1;
}

static void compose(LPARAM flags) {
	update_ime_caret((HWND)(ULONG_PTR)1, WM_IME_COMPOSITION, 0, flags);
}

static LONG cursor(void) {
	// Use the executable import, not the wrapper directly.
	return ImmGetCompositionStringW((HIMC)(ULONG_PTR)1, GCS_CURSORPOS, NULL, 0);
}

static DWORD WINAPI other_thread(void *unused) {
	(void)unused;
	assert(cursor() == 0);
	return 0;
}

int main(void) {
	assert(install_ime_caret());
	assert(install_ime_caret()); // Idempotent, not a recursive hook.
	CompositionQuery system_query = original_composition_query;
	ULONG_PTR *slot = composition_import;
	original_composition_query = test_query;
	assert(cursor() == 0);
	compose(GCS_COMPSTR | CS_INSERTCHAR | CS_NOMOVECARET);
	assert(cursor() == 1); // Korean syllable: move from its start to its end.
	composition_bytes = 4;
	assert(cursor() == 2); // IMM's UTF-16 units, not bytes.
	composition_bytes = 2;
	WCHAR text = 0;
	assert(ImmGetCompositionStringW(active_context, GCS_COMPSTR, &text, sizeof(text)) == 2);
	assert(text == 0xAC00); // Text itself is unchanged.
	assert(ImmGetCompositionStringW(active_context, GCS_RESULTSTR, NULL, 0) == -1);
	assert(ImmGetCompositionStringW((HIMC)(ULONG_PTR)2, GCS_CURSORPOS, NULL, 0) == 0);
	HANDLE thread = CreateThread(NULL, 0, other_thread, NULL, 0, NULL);
	assert(thread != NULL);
	assert(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
	CloseHandle(thread);
	compose(GCS_COMPSTR | GCS_CURSORPOS);
	assert(cursor() == 0); // Explicit zero is a valid position.
	native_cursor = 1;
	assert(cursor() == 1);
	native_cursor = 0;
	compose(GCS_RESULTSTR);
	assert(cursor() == 0);
	const ULONG_PTR other_layouts[] = {0x04110411, 0x08040804, 0x04090409};
	for (int i = 0; i < 3; i++) {
		layout = (HKL)other_layouts[i];
		compose(GCS_COMPSTR);
		assert(cursor() == 0); // Japanese, Chinese, English are untouched.
	}
	layout = (HKL)(ULONG_PTR)0x04120412;
	const UINT resets[] = {WM_IME_STARTCOMPOSITION, WM_IME_ENDCOMPOSITION,
		WM_KILLFOCUS, WM_INPUTLANGCHANGE, WM_IME_SETCONTEXT};
	for (int i = 0; i < 5; i++) {
		compose(GCS_COMPSTR);
		assert(cursor() == 1);
		update_ime_caret(NULL, resets[i], 0, 0);
		assert(cursor() == 0);
	}
	active_context = NULL;
	compose(GCS_COMPSTR);
	assert(cursor() == 0);
	active_context = (HIMC)(ULONG_PTR)1;
	compose(GCS_COMPSTR);
	const LONG invalid_lengths[] = {0, IMM_ERROR_NODATA, IMM_ERROR_GENERAL, 3};
	for (int i = 0; i < 4; i++) {
		composition_bytes = invalid_lengths[i];
		native_cursor = IMM_ERROR_NODATA;
		assert(cursor() == IMM_ERROR_NODATA);
	}
	original_composition_query = system_query;
	uninstall_ime_caret();
	assert(*slot == (ULONG_PTR)system_query);
	assert(caret_context == NULL);
	uninstall_ime_caret();
	assert(install_ime_caret());
	uninstall_ime_caret();
	puts("PASS: Korean caret fallback, explicit cursors, scope, errors, import restoration");
	return 0;
}
