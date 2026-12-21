// Порожні драйвери TinyUSB, яких ми не вживаємо (аудіо, відео, MIDI, мережа, DFU, vendor, увесь USB-хост).
// Таблиця драйверів у бібліотеці (usbd.c) згадує їх усі, і лінкер брав кожен разом зі статичними буферами — ~22 КБ
// внутрішньої RAM назавжди. Імена визначено тут — модулі бібліотеки не потрібні. Файл включає usbdrive_esp.cpp (той самий
// об'єкт, що кличе TinyUSB), інакше лінкер знайшов би бібліотечні раніше. HID — справжній: USB-клавіатура (usbkbd). open() = 0 — «не мій інтерфейс».
#define NILKA_USBD_STUB(P) \
    void P##_init(void) {} \
    bool P##_deinit(void) { return true; } \
    void P##_reset(uint8_t) {} \
    uint16_t P##_open(uint8_t, tusb_desc_interface_t const*, uint16_t) { return 0; } \
    bool P##_control_xfer_cb(uint8_t, uint8_t, tusb_control_request_t const*) { return false; } \
    bool P##_xfer_cb(uint8_t, uint8_t, xfer_result_t, uint32_t) { return true; }

extern "C" {
NILKA_USBD_STUB(audiod)
NILKA_USBD_STUB(videod)
NILKA_USBD_STUB(midid)
NILKA_USBD_STUB(netd)
NILKA_USBD_STUB(vendord)
NILKA_USBD_STUB(dfu_moded)
NILKA_USBD_STUB(dfu_rtd)
bool audiod_xfer_isr(uint8_t, uint8_t, xfer_result_t, uint32_t) {
    return false;
}
void audiod_sof_isr(uint8_t, uint32_t) {
}

// USB-хост: tusb.c і переривання згадують його, але host-режиму ми не вмикаємо
bool tuh_rhport_init(uint8_t, const tusb_rhport_init_t*) {
    return false;
}
bool tuh_deinit(uint8_t) {
    return true;
}
bool tuh_inited(void) {
    return false;
}
void hcd_int_handler(uint8_t, bool) {
}
bool usbh_edpt_claim(uint8_t, uint8_t) {
    return false;
}
bool usbh_edpt_release(uint8_t, uint8_t) {
    return false;
}
bool usbh_edpt_xfer_with_callback(uint8_t, uint8_t, uint8_t*, uint16_t, tuh_xfer_cb_t, uintptr_t) {
    return false;
}
}
#undef NILKA_USBD_STUB
