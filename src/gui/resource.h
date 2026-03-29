#pragma once

/* ── Icons ──────────────────────────────────────────────────────────────────── */
#define IDI_APP                 101
#define IDI_CLIENT              102
#define IDI_SERVER              103

/* ── Tray identifier ─────────────────────────────────────────────────────── */
#define ID_TRAY                 1

/* ── Application-defined window messages ─────────────────────────────────── */
/* Not using WM_USER range (reserved for child controls).
 * WM_APP range is safe for top-level application messages.              */
#define WM_TRAY_ICON            (WM_APP + 1)   /* lParam = mouse msg          */
#define WM_SRV_STATUS           (WM_APP + 2)   /* wParam=1:started 0:stopped  */
#define WM_CLI_STATUS           (WM_APP + 3)   /* wParam=1:connected 0:disco  */

/* ── Context menu ─────────────────────────────────────────────────────────── */
#define IDM_TRAY_CONTEXT        200

#define IDM_SERVER_START        201
#define IDM_SERVER_STOP         202
#define IDM_SERVER_DEVICES      203

#define IDM_CLIENT_CONNECT      210
#define IDM_CLIENT_DISCONNECT   211

#define IDM_ABOUT               220
#define IDM_EXIT                221

/* ── Connect dialog ──────────────────────────────────────────────────────── */
#define IDD_CONNECT             300
#define IDC_CONNECT_HOST        301
#define IDC_CONNECT_PORT        302
#define IDC_CONNECT_BUSID       303

/* ── Devices dialog ──────────────────────────────────────────────────────── */
#define IDD_DEVICES             400
#define IDC_DEVICES_LIST        401
#define IDC_DEVICES_REFRESH     402

/* ── About dialog ────────────────────────────────────────────────────────── */
#define IDD_ABOUT               500
