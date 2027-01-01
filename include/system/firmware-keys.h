#ifndef FIRMWARE_KEYS_H
#define FIRMWARE_KEYS_H

// The public keys a finished firmware may be signed with, each in its PEM form (EC, P-256).
// One is enough. Keep two: one for every day, and a spare whose private part is stored
// somewhere else. If the first one is ever lost or stolen, the boards still take a file that
// was signed with the spare, and that file can bring a new list.
//
// Your own HyphenOS? Put your own keys here, see docs/signed-firmware.md.
//
// tools/firmware/firmware.py reads this file too, so leave the form as it is:
//   R"(-----BEGIN PUBLIC KEY-----
//   ...
//   -----END PUBLIC KEY-----)",
constexpr const char *FIRMWARE_KEYS[] = {
    // the daily one, at AWS KMS
    R"(-----BEGIN PUBLIC KEY-----
MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEy7LYyA1MEh7X1FOZCndr9JRtcMl0
9OrPg4mYTDzeUfYnE6ZSwizCzaJsGRCtwxKL9QaPw2ZHIKUqjv93Rh2NRg==
-----END PUBLIC KEY-----)",
    // the spare one, kept offline
    R"(-----BEGIN PUBLIC KEY-----
MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEA/gNwNh+Ly9tRAMccNEtPE02T02z
pBskWaoOuaLHKWDNkpFVZ6rldEPhLlivbahcv1n/EXZqjYY3tqC8loHzCg==
-----END PUBLIC KEY-----)",
    nullptr, // stays last
};

#endif
