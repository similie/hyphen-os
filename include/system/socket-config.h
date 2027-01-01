#pragma once
#include <Arduino.h>
#include "OwnSettings.h"

#ifndef HYPHEN_CAM_HOST
#define HYPHEN_CAM_HOST "192.168.4.216"
#endif
#ifndef HYPHEN_CAM_PORT
#define HYPHEN_CAM_PORT 554
#endif
#ifndef HYPHEN_WSS_HOST
#define HYPHEN_WSS_HOST "127.0.0.1"
#endif
#ifndef HYPHEN_WSS_PORT
#define HYPHEN_WSS_PORT 7443
#endif
#ifndef HYPHEN_WSS_PATH
#define HYPHEN_WSS_PATH "/"
#endif
#ifndef HYPHEN_WSS_INSECURE
#define HYPHEN_WSS_INSECURE 1 // DEV DEFAULT
#endif
#ifndef HYPHEN_IPCAM_TUNNEL_TIMEOUT_MS
#define HYPHEN_IPCAM_TUNNEL_TIMEOUT_MS 45000
#endif

struct SocketConfig
{
        String camHost;
        uint16_t camPort;

        String wssHost;
        uint16_t wssPort;
        String wssPath;
        bool tlsInsecure;
        uint32_t tunnelTimeoutMs;

        // What is built in, see ownSettingsToo() in Hyphen.cpp.
        static void addTo(hyphen::own::BuiltIn &values)
        {
                values.add("cam_host", HYPHEN_CAM_HOST);
                values.add("cam_port", (long)HYPHEN_CAM_PORT);
                values.add("wss_host", HYPHEN_WSS_HOST);
                values.add("wss_port", (long)HYPHEN_WSS_PORT);
                values.add("wss_path", HYPHEN_WSS_PATH);
                values.add("wss_insecure", (long)HYPHEN_WSS_INSECURE);
        }

        static SocketConfig ofThisBoard()
        {
                SocketConfig c;
                c.camHost = hyphen::own::text("cam_host");
                c.camPort = (uint16_t)hyphen::own::number("cam_port");
                c.wssHost = hyphen::own::text("wss_host");
                c.wssPort = (uint16_t)hyphen::own::number("wss_port");
                c.wssPath = hyphen::own::text("wss_path");
                c.tlsInsecure = hyphen::own::number("wss_insecure") == 1;
                c.tunnelTimeoutMs = (uint32_t)HYPHEN_IPCAM_TUNNEL_TIMEOUT_MS;
                return c;
        }
};
