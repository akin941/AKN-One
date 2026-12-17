/*
 * ui_port_nfc.h — host UI test port: a akn_nfc backend the test drives
 * (TASKS.md AKN-0404): module state, the tag snapshot, polling, writes.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "akn_nfc.h"

void ui_port_nfc_reset(void);
void ui_port_nfc_set_module(akn_nfc_module_t m); /* publishes MODULE */
/* The tag in front of the antenna (NULL: none); publishes TAG or LEFT. */
void ui_port_nfc_set_tag(const akn_nfc_read_t *r);
bool ui_port_nfc_polling(void);
int ui_port_nfc_writes(void);
const uint8_t *ui_port_nfc_last_write(size_t *len);
/* What the next akn_nfc_write_ndef() does: AKN_OK / an error publishes
 * WRITE_DONE / WRITE_FAILED at once; refuse != AKN_OK is returned instead. */
void ui_port_nfc_write_outcome(akn_err_t result, akn_err_t refuse);

/* MIFARE Classic fake (AKN-0013, AKN-0014): default supported; requests complete at once. */
void ui_port_nfc_set_mifare_supported(bool supported);
int ui_port_nfc_mifare_writes(void);
uint8_t ui_port_nfc_last_mifare_block(void);
bool ui_port_nfc_last_mifare_armed(void);
const uint8_t *ui_port_nfc_last_mifare_data(void);
void ui_port_nfc_mifare_outcome(akn_err_t result, akn_err_t refuse);
int ui_port_nfc_mifare_reads(void);
uint8_t ui_port_nfc_last_mifare_read_block(void);
void ui_port_nfc_mifare_read_outcome(akn_err_t result, akn_err_t refuse);
