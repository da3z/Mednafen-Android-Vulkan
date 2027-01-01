"""Explicit device selection for the physical-device UI regression scripts."""
import os


def required_serial():
    value = os.environ.get('ANDROID_SERIAL', '').strip()
    if not value:
        raise RuntimeError('Set ANDROID_SERIAL to the device selected from adb devices.')
    return value


def capture_display_args():
    value = os.environ.get('ANDROID_CAPTURE_DISPLAY', '').strip()
    return ['-d', value] if value else []
