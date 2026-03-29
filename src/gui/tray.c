/*
 * tray.c — Win32 System Tray entry point for MyVH
 *
 * Single hidden-window app; all interaction via the tray icon.
 *
 * Threading model:
 *  - Main thread:  Win32 message loop  (tray icon, dialogs, menus)
 *  - srv_thread:   Enumerates devices, runs TCP listener
 *  - session threads: One per USB/IP client connection (spawned by srv_thread)
 *  - cli_thread:   Connects to remote server, forwards URBs
 *
 * Server/client state is owned by the main thread; threads post
 * WM_SRV_STATUS / WM_CLI_STATUS to report back.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "resource.h"

#include "../common/myvh_log.h"
#include "../server/server_config.h"
#include "../server/device_enum.h"
#include "../server/tcp_listener.h"
#include "../server/usbip_session.h"
#include "../client/usbip_client.h"
#include "../client/vhci_interface.h"

#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "mswsock.lib")

/* ── App state ────────────────────────────────────────────────────────────── */
typedef struct {
    /* Server */
    volatile LONG       srv_running;   /* 1 = server thread active            */
    HANDLE              srv_thread;
    tcp_listener_t     *listener;
    server_config_t     cfg;
    myvh_device_list_t  dev_list;      /* protected by dev_lock               */
    CRITICAL_SECTION    dev_lock;

    /* Client */
    volatile LONG       cli_running;   /* 1 = URB loop active                 */
    HANDLE              cli_thread;
    vhci_handle_t       vhci;
    SOCKET              cli_sock;
    uint32_t            cli_vhci_port;
    char                cli_host[256];
    char                cli_busid[64];
    uint16_t            cli_port;
    BOOL                cli_vhci_ok;   /* driver available?                   */

    /* GUI */
    HINSTANCE           hInst;
    HWND                hWnd;
    NOTIFYICONDATA      nid;
} app_t;

static app_t g;

/* ── Forward declarations ─────────────────────────────────────────────────── */
static LRESULT CALLBACK  wnd_proc       (HWND, UINT, WPARAM, LPARAM);
static INT_PTR CALLBACK  dlg_connect    (HWND, UINT, WPARAM, LPARAM);
static INT_PTR CALLBACK  dlg_devices    (HWND, UINT, WPARAM, LPARAM);
static INT_PTR CALLBACK  dlg_about      (HWND, UINT, WPARAM, LPARAM);
static unsigned __stdcall srv_thread_fn (void *);
static unsigned __stdcall cli_thread_fn (void *);
static void               show_menu     (HWND);
static void               tray_tooltip  (const char *text);

/* ── Per-session thread (one per USB/IP client connection) ────────────────── */
typedef struct { SOCKET sock; char peer[64]; } session_arg_t;

static unsigned __stdcall session_thread_fn(void *arg)
{
    session_arg_t *s = (session_arg_t *)arg;
    EnterCriticalSection(&g.dev_lock);
    myvh_device_list_t *dl = &g.dev_list;   /* read-only snapshot reference  */
    LeaveCriticalSection(&g.dev_lock);

    usbip_session_handle(s->sock, s->peer, &g.cfg, dl);
    closesocket(s->sock);
    free(s);
    return 0;
}

static void on_new_client(SOCKET sock, const char *peer, void *userdata)
{
    (void)userdata;
    session_arg_t *s = (session_arg_t *)malloc(sizeof(*s));
    if (!s) { closesocket(sock); return; }
    s->sock = sock;
    strncpy(s->peer, peer, sizeof(s->peer) - 1);
    CloseHandle((HANDLE)_beginthreadex(NULL, 0, session_thread_fn, s, 0, NULL));
}

/* ── Server thread ────────────────────────────────────────────────────────── */
static unsigned __stdcall srv_thread_fn(void *arg)
{
    (void)arg;

    /* Enumerate USB devices */
    EnterCriticalSection(&g.dev_lock);
    myvh_device_list_free(&g.dev_list);
    memset(&g.dev_list, 0, sizeof(g.dev_list));
    int rc = myvh_device_list_enumerate(&g.dev_list);
    LeaveCriticalSection(&g.dev_lock);

    if (rc != 0) {
        LOG_WARN("gui", "Device enumeration returned %d; continuing with empty list", rc);
    }

    uint16_t port = g.cfg.port ? g.cfg.port : 3240;
    int backlog   = g.cfg.backlog ? g.cfg.backlog : 16;

    g.listener = tcp_listener_create(port, backlog,
                                     g.cfg.worker_threads,
                                     on_new_client, NULL);
    if (!g.listener) {
        LOG_ERR("gui", "Failed to create TCP listener on port %u", port);
        InterlockedExchange(&g.srv_running, 0);
        PostMessage(g.hWnd, WM_SRV_STATUS, 0, 0);
        return 1;
    }

    uint16_t actual_port = tcp_listener_port(g.listener);
    PostMessage(g.hWnd, WM_SRV_STATUS, 1, (LPARAM)actual_port);

    /* Idle until stop signal */
    while (g.srv_running)
        Sleep(200);

    tcp_listener_destroy(g.listener);
    g.listener = NULL;

    EnterCriticalSection(&g.dev_lock);
    myvh_device_list_free(&g.dev_list);
    memset(&g.dev_list, 0, sizeof(g.dev_list));
    LeaveCriticalSection(&g.dev_lock);

    PostMessage(g.hWnd, WM_SRV_STATUS, 0, 0);
    return 0;
}

/* ── Client URB-forwarding thread ─────────────────────────────────────────── */
/*
 * NOTE: Full URB forwarding requires the vhci.sys kernel driver (Phase 4).
 * Without the driver the socket is still established, but the virtual USB
 * device will not appear in Windows Device Manager.
 */
static unsigned __stdcall cli_thread_fn(void *arg)
{
    (void)arg;

    usbip_remote_device_t remote_dev = {0};
    g.cli_sock = usbip_client_attach(g.cli_host, g.cli_port,
                                     g.cli_busid, &remote_dev);
    if (g.cli_sock == INVALID_SOCKET) {
        LOG_ERR("gui", "Failed to attach to %s/%s", g.cli_host, g.cli_busid);
        InterlockedExchange(&g.cli_running, 0);
        PostMessage(g.hWnd, WM_CLI_STATUS, 0, 0);
        return 1;
    }

    /* Plug into virtual USB host controller (if driver is installed) */
    int vhci_port = -1;
    if (g.cli_vhci_ok) {
        vhci_port = vhci_port_alloc(&g.vhci);
        if (vhci_port >= 0) {
            g.cli_vhci_port = (uint32_t)vhci_port;
            VHCI_DEVICE_DESC desc = {0};
            desc.port_id       = g.cli_vhci_port;
            desc.idVendor      = remote_dev.idVendor;
            desc.idProduct     = remote_dev.idProduct;
            desc.bcdDevice     = remote_dev.bcdDevice;
            desc.bDeviceClass  = remote_dev.bDeviceClass;
            desc.bDeviceSubClass = remote_dev.bDeviceSubClass;
            desc.bDeviceProtocol = remote_dev.bDeviceProtocol;
            desc.speed         = remote_dev.speed;
            desc.num_interfaces = remote_dev.num_interfaces;
            vhci_device_plug(&g.vhci, &desc);
        }
    }

    PostMessage(g.hWnd, WM_CLI_STATUS, 1, 0);

    /* URB forwarding loop — requires vhci.sys (Phase 4) */
    if (vhci_port >= 0) {
        const uint32_t BUF = sizeof(VHCI_URB) + 65536;
        VHCI_URB *urb = (VHCI_URB *)malloc(BUF);
        uint8_t  *in_buf = (uint8_t *)malloc(65536);

        if (urb && in_buf) {
            uint32_t seqnum = 1;
            while (g.cli_running) {
                if (vhci_get_urb(&g.vhci, urb, BUF) != 0) break;

                int32_t  status     = 0;
                uint32_t actual_len = 0;

                if (usbip_client_submit(g.cli_sock, seqnum,
                                        g.cli_vhci_port,
                                        urb->ep, urb->direction,
                                        urb->setup,
                                        urb->direction == 0 ? urb->buffer : NULL,
                                        urb->direction == 0 ? urb->buffer_len : 0) != 0)
                    break;

                if (usbip_client_recv_submit(g.cli_sock, seqnum,
                                             &status, in_buf, 65536,
                                             &actual_len) != 0)
                    break;

                /* Build VHCI_URB_RESULT on the stack (header + inline data) */
                size_t res_sz = sizeof(VHCI_URB_RESULT) - 1 + actual_len;
                VHCI_URB_RESULT *res = (VHCI_URB_RESULT *)malloc(res_sz ? res_sz : 1);
                if (!res) break;
                res->urb_id     = urb->urb_id;
                res->status     = status;
                res->actual_len = actual_len;
                if (actual_len) memcpy(res->buffer, in_buf, actual_len);
                vhci_complete_urb(&g.vhci, res, (uint32_t)res_sz);
                free(res);
                seqnum++;
            }
        }
        free(urb);
        free(in_buf);
        vhci_device_unplug(&g.vhci, g.cli_vhci_port);
        vhci_port_free(&g.vhci, g.cli_vhci_port);
    } else {
        /* Driver not present: just keep socket open until disconnect */
        while (g.cli_running) Sleep(500);
    }

    closesocket(g.cli_sock);
    g.cli_sock = INVALID_SOCKET;
    InterlockedExchange(&g.cli_running, 0);
    PostMessage(g.hWnd, WM_CLI_STATUS, 0, 0);
    return 0;
}

/* ── Tray icon helpers ────────────────────────────────────────────────────── */
static void tray_create(void)
{
    memset(&g.nid, 0, sizeof(g.nid));
    g.nid.cbSize           = sizeof(NOTIFYICONDATA);
    g.nid.hWnd             = g.hWnd;
    g.nid.uID              = ID_TRAY;
    g.nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g.nid.uCallbackMessage = WM_TRAY_ICON;
    g.nid.hIcon            = LoadIcon(g.hInst, MAKEINTRESOURCE(IDI_APP));
    if (!g.nid.hIcon)
        g.nid.hIcon        = LoadIcon(NULL, IDI_APPLICATION);
    strncpy(g.nid.szTip, "MyVH  —  Idle", sizeof(g.nid.szTip) - 1);
    Shell_NotifyIcon(NIM_ADD, &g.nid);
}

static void tray_destroy(void)
{
    Shell_NotifyIcon(NIM_DELETE, &g.nid);
}

static void tray_tooltip(const char *text)
{
    strncpy(g.nid.szTip, text, sizeof(g.nid.szTip) - 1);
    g.nid.szTip[sizeof(g.nid.szTip) - 1] = '\0';
    g.nid.uFlags = NIF_TIP;
    Shell_NotifyIcon(NIM_MODIFY, &g.nid);
    g.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;  /* restore */
}

/* ── Context menu ─────────────────────────────────────────────────────────── */
static void show_menu(HWND hwnd)
{
    HMENU base = LoadMenu(g.hInst, MAKEINTRESOURCE(IDM_TRAY_CONTEXT));
    HMENU menu = GetSubMenu(base, 0);

    BOOL srv = (g.srv_running != 0);
    BOOL cli = (g.cli_running != 0);

    EnableMenuItem(menu, IDM_SERVER_START,   MF_BYCOMMAND | (srv ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, IDM_SERVER_STOP,    MF_BYCOMMAND | (srv ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(menu, IDM_CLIENT_CONNECT, MF_BYCOMMAND | (cli ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, IDM_CLIENT_DISCONNECT, MF_BYCOMMAND | (cli ? MF_ENABLED : MF_GRAYED));

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);          /* required: menu closes on click-away */
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN,
                   pt.x, pt.y, 0, hwnd, NULL);
    PostMessage(hwnd, WM_NULL, 0, 0);   /* flush message so menu closes */
    DestroyMenu(base);
}

/* ── Devices dialog ───────────────────────────────────────────────────────── */
static void devices_list_populate(HWND lv)
{
    ListView_DeleteAllItems(lv);

    EnterCriticalSection(&g.dev_lock);
    int n = g.dev_list.count;
    for (int i = 0; i < n; i++) {
        myvh_usb_device_info_t *d = &g.dev_list.devices[i];

        LVITEMA item = {0};
        item.mask     = LVIF_TEXT;
        item.iItem    = i;
        item.pszText  = d->busid;
        ListView_InsertItem(lv, &item);

        char vid_pid[12];
        snprintf(vid_pid, sizeof(vid_pid), "%04X:%04X", d->idVendor, d->idProduct);
        ListView_SetItemText(lv, i, 1, vid_pid);

        static const char *speeds[] = {"?", "Low", "Full", "High", "?", "Super"};
        char *spd = (d->speed < 6) ? (char *)speeds[d->speed] : "?";
        ListView_SetItemText(lv, i, 2, spd);

        /* Friendly name or interface path  */
        char *name = d->friendly_name[0] ? d->friendly_name : d->interface_path;
        ListView_SetItemText(lv, i, 3, name);
    }
    LeaveCriticalSection(&g.dev_lock);
}

static INT_PTR CALLBACK dlg_devices(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;
    switch (msg) {
    case WM_INITDIALOG: {
        HWND lv = GetDlgItem(hDlg, IDC_DEVICES_LIST);
        LVCOLUMNA col = {0};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;

        col.cx = 65;  col.iSubItem = 0; col.pszText = "Bus ID";
        ListView_InsertColumn(lv, 0, &col);
        col.cx = 80;  col.iSubItem = 1; col.pszText = "VID:PID";
        ListView_InsertColumn(lv, 1, &col);
        col.cx = 48;  col.iSubItem = 2; col.pszText = "Speed";
        ListView_InsertColumn(lv, 2, &col);
        col.cx = 260; col.iSubItem = 3; col.pszText = "Device";
        ListView_InsertColumn(lv, 3, &col);

        ListView_SetExtendedListViewStyle(lv,
            LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        /* If server is not running, do a quick one-shot enumeration */
        if (!g.srv_running) {
            EnterCriticalSection(&g.dev_lock);
            myvh_device_list_free(&g.dev_list);
            memset(&g.dev_list, 0, sizeof(g.dev_list));
            myvh_device_list_enumerate(&g.dev_list);
            LeaveCriticalSection(&g.dev_lock);
        }
        devices_list_populate(lv);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_DEVICES_REFRESH: {
            HWND lv = GetDlgItem(hDlg, IDC_DEVICES_LIST);
            if (!g.srv_running) {
                EnterCriticalSection(&g.dev_lock);
                myvh_device_list_free(&g.dev_list);
                memset(&g.dev_list, 0, sizeof(g.dev_list));
                myvh_device_list_enumerate(&g.dev_list);
                LeaveCriticalSection(&g.dev_lock);
            }
            devices_list_populate(lv);
            break;
        }
        case IDOK:
            EndDialog(hDlg, IDOK);
            break;
        }
        break;
    }
    return FALSE;
}

/* ── Connect dialog ───────────────────────────────────────────────────────── */
static INT_PTR CALLBACK dlg_connect(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemTextA(hDlg, IDC_CONNECT_PORT, "3240");
        SetDlgItemTextA(hDlg, IDC_CONNECT_BUSID, "1-1");
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDOK: {
            char host[256] = {0}, port_s[8] = {0}, busid[64] = {0};
            GetDlgItemTextA(hDlg, IDC_CONNECT_HOST,  host,   sizeof(host)  - 1);
            GetDlgItemTextA(hDlg, IDC_CONNECT_PORT,  port_s, sizeof(port_s)- 1);
            GetDlgItemTextA(hDlg, IDC_CONNECT_BUSID, busid,  sizeof(busid) - 1);

            if (!host[0]) {
                MessageBoxA(hDlg, "Please enter a server address.", "MyVH", MB_ICONWARNING);
                break;
            }
            if (!busid[0]) {
                MessageBoxA(hDlg, "Please enter a Bus ID (e.g. 1-1).", "MyVH", MB_ICONWARNING);
                break;
            }

            strncpy(g.cli_host, host, sizeof(g.cli_host) - 1);
            strncpy(g.cli_busid, busid, sizeof(g.cli_busid) - 1);
            g.cli_port = (uint16_t)(atoi(port_s) ? atoi(port_s) : 3240);

            /* Try opening vhci.sys driver (optional) */
            g.cli_vhci_ok = (vhci_open(&g.vhci) == 0);
            if (!g.cli_vhci_ok)
                LOG_WARN("gui", "vhci.sys not found; device won't appear in Device Manager");

            InterlockedExchange(&g.cli_running, 1);
            g.cli_thread = (HANDLE)_beginthreadex(NULL, 0, cli_thread_fn, NULL, 0, NULL);
            EndDialog(hDlg, IDOK);
            break;
        }
        case IDCANCEL:
            EndDialog(hDlg, IDCANCEL);
            break;
        }
        break;
    }
    return FALSE;
}

/* ── About dialog ─────────────────────────────────────────────────────────── */
static INT_PTR CALLBACK dlg_about(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam; (void)wParam;
    if (msg == WM_INITDIALOG) return TRUE;
    if (msg == WM_COMMAND && LOWORD(wParam) == IDOK) {
        EndDialog(hDlg, IDOK);
        return TRUE;
    }
    return FALSE;
}

/* ── Window procedure ─────────────────────────────────────────────────────── */
static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {

    /* Tray icon callbacks */
    case WM_TRAY_ICON:
        if (LOWORD(wParam) != ID_TRAY) break;
        switch ((UINT)lParam) {
        case WM_RBUTTONUP:
            show_menu(hwnd);
            break;
        case WM_LBUTTONDBLCLK:
            DialogBoxA(g.hInst, MAKEINTRESOURCE(IDD_DEVICES), hwnd, dlg_devices);
            break;
        }
        break;

    /* Menu commands */
    case WM_COMMAND:
        switch (LOWORD(wParam)) {

        case IDM_SERVER_START:
            if (!g.srv_running) {
                server_config_load("server.ini", &g.cfg);
                InterlockedExchange(&g.srv_running, 1);
                g.srv_thread = (HANDLE)_beginthreadex(NULL, 0, srv_thread_fn,
                                                      NULL, 0, NULL);
                tray_tooltip("MyVH Server — starting...");
            }
            break;

        case IDM_SERVER_STOP:
            if (g.srv_running) {
                InterlockedExchange(&g.srv_running, 0);
                tray_tooltip("MyVH Server — stopping...");
            }
            break;

        case IDM_SERVER_DEVICES:
            DialogBoxA(g.hInst, MAKEINTRESOURCE(IDD_DEVICES), hwnd, dlg_devices);
            break;

        case IDM_CLIENT_CONNECT:
            if (!g.cli_running)
                DialogBoxA(g.hInst, MAKEINTRESOURCE(IDD_CONNECT), hwnd, dlg_connect);
            break;

        case IDM_CLIENT_DISCONNECT:
            if (g.cli_running) {
                InterlockedExchange(&g.cli_running, 0);
                tray_tooltip("MyVH Client — disconnecting...");
            }
            break;

        case IDM_ABOUT:
            DialogBoxA(g.hInst, MAKEINTRESOURCE(IDD_ABOUT), hwnd, dlg_about);
            break;

        case IDM_EXIT:
            InterlockedExchange(&g.srv_running, 0);
            InterlockedExchange(&g.cli_running, 0);
            DestroyWindow(hwnd);
            break;
        }
        break;

    /* Server status update (posted by srv_thread_fn) */
    case WM_SRV_STATUS: {
        char tip[128];
        if (wParam) {
            snprintf(tip, sizeof(tip),
                     "MyVH Server  —  port %d  |  %d device(s)",
                     (int)lParam, g.dev_list.count);
        } else {
            snprintf(tip, sizeof(tip), "MyVH  —  Idle");
            if (g.srv_thread) { CloseHandle(g.srv_thread); g.srv_thread = NULL; }
        }
        tray_tooltip(tip);
        break;
    }

    /* Client status update (posted by cli_thread_fn) */
    case WM_CLI_STATUS: {
        char tip[128];
        if (wParam) {
            snprintf(tip, sizeof(tip),
                     "MyVH Client  —  %s / %s", g.cli_host, g.cli_busid);
        } else {
            snprintf(tip, sizeof(tip), "MyVH  —  Idle");
            if (g.cli_thread) { CloseHandle(g.cli_thread); g.cli_thread = NULL; }
            if (g.cli_vhci_ok) { vhci_close(&g.vhci); g.cli_vhci_ok = FALSE; }
        }
        tray_tooltip(tip);
        break;
    }

    case WM_DESTROY:
        tray_destroy();
        PostQuitMessage(0);
        break;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* ── WinMain ──────────────────────────────────────────────────────────────── */
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev,
                   LPSTR lpCmdLine, int nCmdShow)
{
    (void)hPrev; (void)lpCmdLine; (void)nCmdShow;

    /* Single-instance guard */
    HANDLE mutex = CreateMutexA(NULL, TRUE, "MyVH_GUI_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        MessageBoxA(NULL, "MyVH is already running.\n"
                    "Look for its icon in the system tray.",
                    "MyVH", MB_ICONINFORMATION);
        return 0;
    }

    /* Winsock */
    WSADATA wsd;
    WSAStartup(MAKEWORD(2, 2), &wsd);

    /* Common controls (ListView etc.) */
    INITCOMMONCONTROLSEX icex = { sizeof(icex), ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icex);

    /* Logger */
    myvh_log_set_level(LOG_LEVEL_INFO);

    /* App state */
    memset(&g, 0, sizeof(g));
    g.hInst    = hInst;
    g.cli_sock = INVALID_SOCKET;
    g.vhci.h   = INVALID_HANDLE_VALUE;
    InitializeCriticalSection(&g.dev_lock);

    /* Window class (hidden message-only window) */
    WNDCLASSEXA wc = {0};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = hInst;
    wc.lpszClassName = "MyVH_TrayWnd";
    RegisterClassExA(&wc);

    g.hWnd = CreateWindowExA(0, "MyVH_TrayWnd", "MyVH",
                              WS_POPUP, 0, 0, 1, 1,
                              HWND_MESSAGE, NULL, hInst, NULL);
    if (!g.hWnd) {
        WSACleanup();
        CloseHandle(mutex);
        return 1;
    }

    tray_create();

    /* Message loop */
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }

    /* Clean up threads */
    if (g.srv_running) {
        InterlockedExchange(&g.srv_running, 0);
        if (g.srv_thread) { WaitForSingleObject(g.srv_thread, 5000);
                            CloseHandle(g.srv_thread); }
    }
    if (g.cli_running) {
        InterlockedExchange(&g.cli_running, 0);
        if (g.cli_thread) { WaitForSingleObject(g.cli_thread, 5000);
                            CloseHandle(g.cli_thread); }
    }

    DeleteCriticalSection(&g.dev_lock);
    WSACleanup();
    CloseHandle(mutex);
    return (int)m.wParam;
}
