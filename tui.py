#!/usr/bin/env python3

import argparse
import sys

import requests
from pynput import keyboard

# USB HID Usage IDs for 104-key American (ANSI) Layout
HID_MAP = {
    # --- Letters ---
    'a': 0x04, 'b': 0x05, 'c': 0x06, 'd': 0x07, 'e': 0x08, 'f': 0x09, 'g': 0x0a,
    'h': 0x0b, 'i': 0x0c, 'j': 0x0d, 'k': 0x0e, 'l': 0x0f, 'm': 0x10, 'n': 0x11,
    'o': 0x12, 'p': 0x13, 'q': 0x14, 'r': 0x15, 's': 0x16, 't': 0x17, 'u': 0x18,
    'v': 0x19, 'w': 0x1a, 'x': 0x1b, 'y': 0x1c, 'z': 0x1d,

    # --- Numbers (Top Row) ---
    '1': 0x1e, '2': 0x1f, '3': 0x20, '4': 0x21, '5': 0x22,
    '6': 0x23, '7': 0x24, '8': 0x25, '9': 0x26, '0': 0x27,

    # --- System & Editing ---
    'enter': 0x28, 'esc': 0x29, 'backspace': 0x2a, 'tab': 0x2b, 'space': 0x2c,
    'minus': 0x2d, 'equal': 0x2e, 'left_bracket': 0x2f, 'right_bracket': 0x30,
    'backslash': 0x31, 'semicolon': 0x33, 'quote': 0x34, 'grave': 0x35,
    'comma': 0x36, 'period': 0x37, 'slash': 0x38, 'caps_lock': 0x39,

    # --- Function Keys ---
    'f1': 0x3a, 'f2': 0x3b, 'f3': 0x3c, 'f4': 0x3d, 'f5': 0x3e, 'f6': 0x3f,
    'f7': 0x40, 'f8': 0x41, 'f9': 0x42, 'f10': 0x43, 'f11': 0x44, 'f12': 0x45,

    # --- Navigation ---
    'print_screen': 0x46, 'scroll_lock': 0x47, 'pause': 0x48, 'insert': 0x49,
    'home': 0x4a, 'page_up': 0x4b, 'delete': 0x4c, 'end': 0x4d, 'page_down': 0x4e,
    'right': 0x4f, 'left': 0x50, 'down': 0x51, 'up': 0x52,

    # --- Keypad (Numlock ON) ---
    'num_lock': 0x53, 'kp_divide': 0x54, 'kp_multiply': 0x55, 'kp_minus': 0x56,
    'kp_plus': 0x57, 'kp_enter': 0x58, 'kp_1': 0x59, 'kp_2': 0x5a, 'kp_3': 0x5b,
    'kp_4': 0x5c, 'kp_5': 0x5d, 'kp_6': 0x5e, 'kp_7': 0x5f, 'kp_8': 0x60,
    'kp_9': 0x61, 'kp_0': 0x62, 'kp_period': 0x63,

    # --- Modifiers & Extras ---
    'ctrl': 0xe0, 'shift': 0xe1, 'alt': 0xe2, 'cmd': 0xe3,       # Left side
    'ctrl_r': 0xe4, 'shift_r': 0xe5, 'alt_r': 0xe6, 'cmd_r': 0xe7,  # Right side
    'menu': 0x65  # The Application/Menu key (104th key)
}


def send_key(hid_code, action, url):
    try:
        payload = bytes([hid_code, action])
        headers = {'Content-Type': 'application/octet-stream'}
        requests.post(url, data=payload, headers=headers)
    except Exception as e:
        print(f"Network Error: {e}")


def on_press(key, url):
    name = get_key_name(key)
    if name in HID_MAP:
        send_key(HID_MAP[name], 1, url)


def on_release(key, url):
    name = get_key_name(key)
    if name in HID_MAP:
        send_key(HID_MAP[name], 0, url)
    if key == keyboard.Key.esc:
        return False


def get_key_name(key):
    try:
        return key.char.lower()
    except AttributeError:
        # Clean up pynput's "Key.ctrl_l" to just "ctrl"
        return str(key).replace('Key.', '').replace('_l', '').replace('_r', '_r')


def main():

    parser = argparse.ArgumentParser(
        description="ANSI 104-Key Bridge Active. Press ESC to quit."
    )

    parser.add_argument( "--address", required=True, type=str,  help="IP address of a WiFi keyboard")

    args = parser.parse_args()

    kbd_ep = f'http://{args.address}/kbd'
    info_ep =  f'http://{args.address}/info'

    try:
        response = requests.get(info_ep)
        print(response.text)
    except Exception as e:
        print(f"Network Error: {e}")
        sys.exit(1)

    with keyboard.Listener(on_press=lambda k: on_press(k, kbd_ep), on_release=lambda k: on_release(k, kbd_ep)) as listener:
        listener.join()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nProcess interrupted by user.")
        sys.exit(0)
