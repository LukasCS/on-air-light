// Copy this file to secrets.h and fill it in. secrets.h is in .gitignore.
#pragma once

#define LAMP_WIFI_SSID "your-wifi-name"
#define LAMP_WIFI_PASSWORD "your-wifi-password"

// Shared secret for POST /stream and POST /ci. Leave empty to allow anyone on the LAN.
#define LAMP_TOKEN "change-me"

// Repository whose newest GitHub Actions run sets the CI color. Leave GH_REPO empty to
// turn polling off and set CI only with POST /ci.
#define LAMP_GH_OWNER "LukasCS"
#define LAMP_GH_REPO ""
// Optional fine-grained token with read access to Actions, for private repositories or to
// avoid the 60 requests per hour limit for unauthenticated calls.
#define LAMP_GH_TOKEN ""
