#ifndef IME_CARET_H
#define IME_CARET_H

#include <imm.h>
#include <stdint.h>

typedef LONG (WINAPI *CompositionQuery)(HIMC, DWORD, LPVOID, DWORD);
static CompositionQuery original_composition_query = NULL;
static ULONG_PTR *composition_import = NULL;
static DWORD caret_thread = 0;
static HIMC caret_context = NULL;

// A Korean composition update may omit GCS_CURSORPOS. Querying it then yields
// a stale zero in Microsoft's IME. Only that missing-position case uses the end.
static void update_ime_caret(HWND hwnd, UINT message, WPARAM wparam, LPARAM flags) {
	if (message == WM_IME_COMPOSITION) {
		caret_context = NULL;
		if ((flags & GCS_COMPSTR) && !(flags & GCS_CURSORPOS) &&
				PRIMARYLANGID(LOWORD((ULONG_PTR)GetKeyboardLayout(0))) == LANG_KOREAN) {
			HIMC context = ImmGetContext(hwnd);
			if (context != NULL) {
				caret_context = context;
				ImmReleaseContext(hwnd, context);
			}
		}
	} else if (message == WM_IME_STARTCOMPOSITION || message == WM_IME_ENDCOMPOSITION ||
			message == WM_KILLFOCUS || message == WM_INPUTLANGCHANGE ||
			(message == WM_IME_SETCONTEXT && !wparam)) {
		caret_context = NULL;
	}
}

static LONG WINAPI query_composition_with_caret(HIMC context, DWORD index, LPVOID buffer, DWORD size) {
	if (index == GCS_CURSORPOS && GetCurrentThreadId() == caret_thread &&
			context != NULL && context == caret_context) {
		LONG bytes = original_composition_query(context, GCS_COMPSTR, NULL, 0);
		if (bytes > 0 && bytes % sizeof(WCHAR) == 0) return bytes / (LONG)sizeof(WCHAR);
	}
	return original_composition_query(context, index, buffer, size);
}

static BOOL replace_composition_import(ULONG_PTR *slot, ULONG_PTR expected, ULONG_PTR replacement) {
	DWORD protection, ignored;
	if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) return FALSE;
	BOOL replaced = InterlockedCompareExchangePointer((PVOID volatile *)slot,
			(PVOID)replacement, (PVOID)expected) == (PVOID)expected;
	VirtualProtect(slot, sizeof(*slot), protection, &ignored);
	return replaced;
}

// Change only the executable's IMM import, never imm32.dll or other extensions.
// No offsets into Godot objects or version-dependent machine code are used.
static BOOL install_ime_caret(void) {
	if (composition_import != NULL) return TRUE;
	BYTE *base = (BYTE *)GetModuleHandleW(NULL);
	if (base == NULL) return FALSE;
	IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
	if (dos->e_magic != IMAGE_DOS_SIGNATURE) return FALSE;
	IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE) return FALSE;
	IMAGE_DATA_DIRECTORY directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!directory.VirtualAddress || directory.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return FALSE;
	IMAGE_IMPORT_DESCRIPTOR *imports = (IMAGE_IMPORT_DESCRIPTOR *)(base + directory.VirtualAddress);
	for (DWORD i = 0; i < directory.Size / sizeof(*imports) && imports[i].Name; i++) {
		if (lstrcmpiA((char *)(base + imports[i].Name), "imm32.dll") != 0) continue;
		if (!imports[i].OriginalFirstThunk || !imports[i].FirstThunk) continue;
		IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + imports[i].OriginalFirstThunk);
		IMAGE_THUNK_DATA *slots = (IMAGE_THUNK_DATA *)(base + imports[i].FirstThunk);
		for (; names->u1.AddressOfData; names++, slots++) {
			if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
			IMAGE_IMPORT_BY_NAME *name = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
			if (lstrcmpA((char *)name->Name, "ImmGetCompositionStringW") != 0) continue;
			ULONG_PTR *slot = (ULONG_PTR *)&slots->u1.Function;
			original_composition_query = (CompositionQuery)*slot;
			caret_thread = GetCurrentThreadId();
			if (!replace_composition_import(slot, (ULONG_PTR)original_composition_query,
					(ULONG_PTR)query_composition_with_caret)) return FALSE;
			composition_import = slot;
			return TRUE;
		}
	}
	return FALSE;
}

static void uninstall_ime_caret(void) {
	caret_context = NULL;
	if (composition_import != NULL && replace_composition_import(composition_import,
			(ULONG_PTR)query_composition_with_caret, (ULONG_PTR)original_composition_query)) {
		composition_import = NULL;
	}
}

#endif
