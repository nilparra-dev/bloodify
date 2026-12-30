/// Internal glue between the desktop window/tray module and the system media controls module.
#pragma once

#include "wh_common.h"

/// Event kinds stored in the desktop user-event queue. Matches the Blood mapping.
enum {
    WH_EVENT_TRAY_COMMAND = 0,
    WH_EVENT_MEDIA_PLAY_PAUSE = 1,
    WH_EVENT_MEDIA_NEXT = 2,
    WH_EVENT_MEDIA_PREVIOUS = 3,
    WH_EVENT_MEDIA_STOP = 4,
    WH_EVENT_SECOND_INSTANCE = 5,
};

/// Pushes one user event into the bounded desktop event queue (oldest dropped when full).
void wh_desktop_push_event(uint32_t kind, const char *id, size_t id_len);

/// Ends the wait of the interface thread, from any thread.
void wh_desktop_wake(void);

/// Class of the hidden message window, by which a second launch finds the running copy.
#define WH_HOST_WINDOW_CLASS L"BloodifyHostWindow"
/// Marks a WM_COPYDATA message that carries a playback command.
#define WH_COPY_COMMAND 0x424C4F44u

/// Handles the messages of the app's taskbar button on the window's thread.
bool wh_taskbar_message(HWND hwnd, UINT msg, WPARAM wp);

/// Queues a playback command sent by another launch. False for anything else.
bool wh_taskbar_take_command(const char *id, size_t len);

/// Called on the hidden message thread once its window exists. Sets up the system media
/// transport controls, or global media hotkeys when SMTC is unavailable.
void wh_media_thread_init(HWND hwnd);

/// Handles WM_HOTKEY on the hidden message thread. Returns true when the key was one of ours.
bool wh_media_handle_hotkey(WPARAM wp);

/// Updates or clears the system media transport controls. `has_art` must be 0 or 1; when 1,
/// `art` holds width*height*4 RGBA8 bytes. Returns 0 on success or an error code.
uint32_t wh_media_update(const uint8_t *title, uint64_t title_len,
                         const uint8_t *artist, uint64_t artist_len,
                         const uint8_t *album, uint64_t album_len,
                         uint32_t playing, uint32_t can_next, uint32_t can_previous,
                         uint32_t has_art, uint32_t art_w, uint32_t art_h,
                         const uint8_t *art, uint64_t art_len);
void wh_media_clear(void);
