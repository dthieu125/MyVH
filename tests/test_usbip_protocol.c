/*
 * test_usbip_protocol.c — Unit tests for USB/IP protocol definitions
 *
 * Tests: struct layout sizes, constant values, and byte-order helpers.
 * Self-contained: no external test framework required.
 */

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>

#include "../src/common/usbip_protocol.h"

/* ── Minimal test runner ──────────────────────────────────────────────────── */
static int g_total = 0;
static int g_failed = 0;

#define CHECK(expr) do { \
    ++g_total; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL  %s:%d  %s\n", __FILE__, __LINE__, #expr); \
        ++g_failed; \
    } \
} while (0)

#define TEST(name) static void name(void)

/* ── Tests ────────────────────────────────────────────────────────────────── */

TEST(test_version_constant)
{
    CHECK(USBIP_PROTOCOL_VERSION == 0x0111);
    CHECK(USBIP_DEFAULT_TCP_PORT == 3240);
}

TEST(test_opcode_values)
{
    /* Request flag */
    CHECK((USBIP_OP_REQUEST & 0x8000) != 0);

    /* Request opcodes carry the high bit */
    CHECK((USBIP_OP_REQ_DEVLIST & 0x8000) != 0);
    CHECK((USBIP_OP_REQ_IMPORT  & 0x8000) != 0);

    /* Reply opcodes do NOT carry the high bit */
    CHECK((USBIP_OP_REP_DEVLIST & 0x8000) == 0);
    CHECK((USBIP_OP_REP_IMPORT  & 0x8000) == 0);

    /* Low bytes */
    CHECK((USBIP_OP_REQ_DEVLIST & 0xFF) == USBIP_OP_DEVLIST);
    CHECK((USBIP_OP_REQ_IMPORT  & 0xFF) == USBIP_OP_IMPORT);
}

TEST(test_urb_command_values)
{
    CHECK(USBIP_CMD_SUBMIT  == 0x00000001);
    CHECK(USBIP_CMD_UNLINK  == 0x00000002);
    CHECK(USBIP_RET_SUBMIT  == 0x00000003);
    CHECK(USBIP_RET_UNLINK  == 0x00000004);

    /* Commands and replies must be distinct */
    CHECK(USBIP_CMD_SUBMIT != USBIP_RET_SUBMIT);
    CHECK(USBIP_CMD_UNLINK != USBIP_RET_UNLINK);
}

TEST(test_struct_sizes)
{
    /* OP_REQ_DEVLIST: 2 + 2 + 4 = 8 bytes */
    CHECK(sizeof(usbip_op_req_devlist_t) == 8);

    /* OP_REP_DEVLIST header: 2 + 2 + 4 + 4 = 12 bytes */
    CHECK(sizeof(usbip_op_rep_devlist_hdr_t) == 12);

    /* OP_REQ_IMPORT: 2 + 2 + 4 + 32 = 40 bytes */
    CHECK(sizeof(usbip_op_req_import_t) == 8 + USBIP_BUSID_SIZE);

    /* OP_REP_IMPORT header: 2 + 2 + 4 = 8 bytes */
    CHECK(sizeof(usbip_op_rep_import_hdr_t) == 8);

    /* Basic URB header: 5 × 4 = 20 bytes */
    CHECK(sizeof(usbip_header_basic_t) == 20);

    /* CMD_SUBMIT payload: 48 - 20 = 28 bytes */
    CHECK(sizeof(usbip_cmd_submit_t) == 28);

    /* RET_SUBMIT payload: 48 - 20 = 28 bytes */
    CHECK(sizeof(usbip_ret_submit_t) == 28);

    /* CMD_UNLINK payload: 28 bytes */
    CHECK(sizeof(usbip_cmd_unlink_t) == 28);

    /* RET_UNLINK payload: 28 bytes */
    CHECK(sizeof(usbip_ret_unlink_t) == 28);

    /* USB device descriptor: PATH(256) + BUSID(32) + ... */
    CHECK(sizeof(usbip_usb_device_t) >= USBIP_PATH_SIZE + USBIP_BUSID_SIZE);
}

TEST(test_busid_size)
{
    /* USBIP_BUSID_SIZE must accommodate "255-255\0" (8 chars) comfortably */
    CHECK(USBIP_BUSID_SIZE >= 8);

    /* USBIP_PATH_SIZE must accommodate long sysfs paths */
    CHECK(USBIP_PATH_SIZE >= 64);
}

TEST(test_status_codes)
{
    /* All error codes must be negative (Linux errno convention) */
    CHECK(USBIP_STATUS_OK       == 0);
    CHECK(USBIP_STATUS_ENODEV   < 0);
    CHECK(USBIP_STATUS_ENOENT   < 0);
    CHECK(USBIP_STATUS_ECONNRESET < 0);
    CHECK(USBIP_STATUS_EPIPE    < 0);
    CHECK(USBIP_STATUS_EACCES   < 0);

    /* All error codes must be distinct */
    CHECK(USBIP_STATUS_ENODEV   != USBIP_STATUS_ENOENT);
    CHECK(USBIP_STATUS_ENODEV   != USBIP_STATUS_ECONNRESET);
    CHECK(USBIP_STATUS_ENODEV   != USBIP_STATUS_EPIPE);
    CHECK(USBIP_STATUS_ENODEV   != USBIP_STATUS_EACCES);
}

TEST(test_byte_order_helpers)
{
    /* hton / ntoh round trip */
    uint16_t v16 = 0x1234;
    uint32_t v32 = 0x12345678;

    CHECK(usbip_ntoh16(usbip_hton16(v16)) == v16);
    CHECK(usbip_ntoh32(usbip_hton32(v32)) == v32);

    /* Known values: on any endian machine, round-trip must restore original */
    CHECK(usbip_ntoh32(usbip_hton32(USBIP_CMD_SUBMIT)) == USBIP_CMD_SUBMIT);
    CHECK(usbip_ntoh16(usbip_hton16(USBIP_PROTOCOL_VERSION)) == USBIP_PROTOCOL_VERSION);
}

TEST(test_direction_constants)
{
    CHECK(USBIP_DIR_OUT == 0);
    CHECK(USBIP_DIR_IN  == 1);
    CHECK(USBIP_DIR_OUT != USBIP_DIR_IN);
}

TEST(test_speed_constants)
{
    /* Speeds should be ordered: Low < Full < High < Super */
    CHECK(USB_SPEED_LOW   < USB_SPEED_FULL);
    CHECK(USB_SPEED_FULL  < USB_SPEED_HIGH);
    CHECK(USB_SPEED_HIGH  < USB_SPEED_SUPER);
}

/* ── main ─────────────────────────────────────────────────────────────────── */
int main(void)
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    test_version_constant();
    test_opcode_values();
    test_urb_command_values();
    test_struct_sizes();
    test_busid_size();
    test_status_codes();
    test_byte_order_helpers();
    test_direction_constants();
    test_speed_constants();

    WSACleanup();

    printf("%s  (%d/%d passed)\n",
           (g_failed == 0) ? "PASS" : "FAIL",
           g_total - g_failed, g_total);

    return (g_failed == 0) ? 0 : 1;
}
