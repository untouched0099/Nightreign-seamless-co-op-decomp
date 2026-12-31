# Rejoin menu research

## Target

The installed `nightreign.exe` is the v1.03.3 executable used by this repository's research. Its RTTI contains `CS::TitleTopDialog`, `CS::MainDialog`, `CS::TitleFlowStep`, `CS::TitleFlowContext`, and `CS::CSMenuManImp`. The title UI and menu manager are therefore present in the exact game build available for analysis.

## What this establishes

- A visible entry can likely be integrated through the title dialog/menu flow; this is a better match for the requested Rejoin button than a keyboard shortcut.
- The current reconstruction does not implement this UI. Existing hooks cover networking, world, parameters, and `CSQuickMatchLobbyContext`, but do not expose a menu-item insertion API.
- RTTI presence alone does not identify the title dialog's item-list layout, item construction function, localized label source, or callback dispatch. A safe button hook needs those pieces before changing a menu object.

## First pass through title dialog code

The `TitleTopDialog` vtable resolves to a custom method at `0x140aa98d0`; the related custom `MainDialog` method is at `0x14078e250`. The title method references animation names `FadeIn`, `Loop`, and `TextFadeOut`, and reads state around offsets `+0xdf0`, `+0xe10`, and `+0xe58`. The MainDialog method iterates records through a vector-like range at `+0x208/+0x210`, with a stride of `0x100` in the observed loop. These are useful trace points, but neither disassembly yet identifies a safe way to append a selectable item or its callback.

The `TitleTopDialog` constructor is `0x140aa7fb0`. After initializing its own fields, it tail-calls `0x14078bda0`, which installs a base-dialog vtable and initializes shared dialog storage, including the range later read at `+0x208/+0x210`. This narrows the next trace to the shared dialog's add/remove item routines and the listener objects attached to each `0x100` record.

The shared constructor calls `0x14078b770` on the field at `this+0x200`; the update method then reads the begin/end pointers at `this+0x208/+0x210` and walks entries at `0x100` intervals. Disassembly of the call target and `0x14078bb80` shows cleanup behavior: it clears owned subobjects at record offsets `+0x80` and `+0xc0`, then releases the record range. So this helper is not the insertion path. The element type remains unknown; the next useful xrefs are callers that grow or populate this `0x100`-stride range.

RTTI also identifies `MenuMethodListener<MainDialog, ...>` (vtable `0x142c5de88`) and `MenuMemberFuncJob<TitleTopDialog>` (vtable `0x142c6c4a0`). The title job vtable has methods at `0x140aa9870`, `0x140aa9da0`, `0x140aafc70`, `0x140aae420`, and `0x140ab1ac0`; these are now the next callback/job trace targets. This gives a direct route from UI event handling toward title flow jobs, though item creation is still unresolved.

First pass on those job methods shows `0x140aa9da0`, `0x140aafc70`, and `0x140ab1ac0` are tiny object/vtable setup thunks; `0x140aae420` is a cleanup/copy path. `0x140aa9870` is the substantive method, but its entry immediately jumps into an obfuscated/shared code region, so the static pass does not recover its callback target. The vtable alone is not enough to wire a safe menu item.

That shared path is now traced one level further: `MenuMemberFuncJob<TitleTopDialog>::run` takes a callable/context from `this+0x18` and invokes the callable indirectly with the title flow context. Thus menu selection dispatches through a stored callable, rather than a fixed TitleTopDialog virtual method. The unresolved part is how MainDialog stores/creates these jobs in its `0x100`-stride range and how its UI listener maps a selected row to one of them.

The `MenuMethodListener<MainDialog>` invoke slot is simpler: `0x1409e30f0` loads a function pointer from listener `+0x10`, a context pointer from `+0x08`, and a captured integer offset from `+0x18`, then calls the function with the selected row address plus that offset. This establishes the listener ABI. The missing piece is still the menu row/label insertion path.

## Rejoin prerequisites beyond the button

- The current session documentation leaves the actual accepted-join-to-`JoinLobby` path unresolved.
- A fresh process needs a persisted target lobby and a way to enter through the original Seamless session state machine.
- The host must retain the disconnected member's game-side record and character and accept that member's return. The repository's disconnect research identifies possible hooks but has no confirmed host-side trace for a dropped guest.

## Next analysis step

Trace `TitleTopDialog` construction and its menu-item callback path in the v1.03.3 executable, then trace how a normal Steam invite from the title screen is transferred into the Seamless session state. Keep the existing protected `nrsc.dll` loaded and unchanged while developing any companion extension.
