#ifndef POWERPIN_H
#define POWERPIN_H

#ifdef __cplusplus
extern "C"
{
#endif // __cplusplus

void powerpin_set();
void powerpin_reset();
// Serial log back on GPIO1 after powerpin_reset(): call only when external power (USB) keeps the device on.
void powerpin_restore_console();
// Buttons back to their pull-ups after a power-off that did not happen (USB, RTC INT): powerpin_reset() lets them float.
void powerpin_restore_buttons();

#ifdef __cplusplus
}
#endif // __cplusplus

#endif
