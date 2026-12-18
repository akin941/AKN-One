/*
 * node_pins.h — the single place where the ESP32-C3 helper node's optional
 * backup peripheral GPIO numbers live (AKN-0036, ADR-0084; HARDWARE.md §4.1).
 * The node firmware does not include akn_board (separate target); this header
 * is the node-side pin source, used only by node_nfc.c and node_ir.c.
 *
 * ESP32-C3 Super Mini pin budget: GPIO2/8/9 are strapping/boot pins, GPIO18/19
 * are native USB D-/D+ and GPIO20/21 are UART0; GPIO11..17 are not present on
 * the C3. The clean free pins are 0,1,3,4,5,6,7,10; seven of them are used
 * here (SPI RC522 + IR RX/TX) and GPIO10 stays free.
 */
#pragma once

#define NODE_PIN_RC522_SCK  4 /* SPI2_SCK */
#define NODE_PIN_RC522_MOSI 6 /* SPI2_MOSI */
#define NODE_PIN_RC522_MISO 5 /* SPI2_MISO */
#define NODE_PIN_RC522_CS   7 /* RC522 SDA / SS (SPI chip select) */
#define NODE_PIN_RC522_RST  3 /* RC522 RST (active low, held high to run) */
#define NODE_PIN_IR_RX      1 /* 38 kHz IR receiver output (RMT RX) */
#define NODE_PIN_IR_TX      0 /* IR LED via BC337-40 base resistor (RMT TX) */
