#ifndef ATAEGINA_USB_EHCI_KBD_H
#define ATAEGINA_USB_EHCI_KBD_H

#include <stdint.h>

/* Initialize Zynq USB0 controller in EHCI Host mode */
void usb_kbd_init(void);

/* Poll USB0 port (handles hot-plug enumeration & HID Boot Keyboard reports).
 * Returns 1 if a USB keyboard is currently connected and active, 0 otherwise.
 * Outputs:
 *   *out_base_mask : 16-bit base key mask (matches firmware/common/keyboard.h)
 *   *out_ext_mask  : 8-bit extended key mask (bits 0..6 = keys 1..7)
 *   *out_f12_edge  : set to 1 on rising edge of F12 (trigger SD save flush)
 */
int usb_kbd_poll(uint16_t *out_base_mask, uint8_t *out_ext_mask, int *out_f12_edge);

#endif /* ATAEGINA_USB_EHCI_KBD_H */
