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

#ifdef __cplusplus
}
#endif // __cplusplus

#endif
