/*
 * Copyright (C) 2026 Ihor Olkhovskyi <ihor@provoip.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

// Helpers for SIP TLS cipher lists and protocol versions, and SRTP crypto
// suites: the --tls-ciphers / --tls-version options and the tls_ciphers /
// tls_version / srtp_crypto XML attributes.
//
// Lists accept ':' or ',' as separators. The parse functions return false and
// set err (naming the bad value) on invalid input.

#ifndef VOIP_RANGER_TLS_OPTS_H
#define VOIP_RANGER_TLS_OPTS_H

#include <string>
#include <vector>

// --- TLS ciphers -----------------------------------------------------------

// Cipher names -> PJSIP cipher IDs, in the given order. Each name must be a
// cipher this build supports; OpenSSL keywords (DEFAULT, @SECLEVEL=n) are
// rejected.
bool vr_parse_tls_ciphers(const std::string &val, std::vector<int> &ids, std::string &err);

// Every TLS cipher name this build supports (what --tls-list-ciphers prints).
std::vector<std::string> vr_tls_available_cipher_names();

// Cipher IDs -> "NAME:NAME", or "default" for an empty list (for logs).
std::string vr_tls_cipher_names(const std::vector<int> &ids);

// Warns when the cipher list cannot be applied to an allowed version: TLS 1.3
// allowed but no TLS_* suite listed, or TLS 1.2 allowed but only TLS_* suites
// listed. OpenSSL then silently uses its defaults for that version.
void vr_tls_warn_combination(const std::string &ctx, const std::vector<int> &ids, unsigned proto);

// --- TLS versions ----------------------------------------------------------

// "tlsv1_2", "tlsv1_3", "tlsv1_2,tlsv1_3", "tlsv1_2+" or "tlsv1_3+" (a '+' adds
// every newer version) -> PJ_SSL_SOCK_PROTO_* bitmask. TLS 1.0/1.1 and SSL are
// rejected: TLS 1.2 is the lowest supported version.
bool vr_parse_tls_version(const std::string &val, unsigned &proto, std::string &err);

// PJSIP's default SIP TLS bitmask (PJSIP_SSL_DEFAULT_PROTO: TLS 1.0-1.2).
unsigned vr_tls_default_proto();

// Bitmask -> "TLSv1.2,TLSv1.3" (for logs).
std::string vr_tls_proto_str(unsigned proto);

// The version an established connection uses. PJSIP only reports the allowed
// bitmask, so it is derived: a single allowed version is that version; a TLS
// 1.3 suite (TLS_*) means TLS 1.3; anything else is TLS 1.2 (OpenSSL 3 cannot
// negotiate TLS 1.0/1.1 at its default security level, which voip_ranger
// never lowers).
std::string vr_tls_negotiated_version(unsigned proto_mask, const std::string &cipher);

// --- SRTP crypto suites ----------------------------------------------------

// srtp_crypto list -> suite names in their canonical spelling, in the given
// order. Each name must be a suite compiled into this build.
bool vr_parse_srtp_crypto(const std::string &val, std::vector<std::string> &names, std::string &err);

// Can DTLS-SRTP negotiate any of these suites? Only AES_CM_128_HMAC_SHA1_80/32
// and AEAD_AES_128/256_GCM have a DTLS-SRTP profile.
bool vr_srtp_crypto_has_dtls_profile(const std::vector<std::string> &names);

// --- Debug listings (logDEBUG, each logged once per run) -------------------

// Every TLS cipher this build supports. Called on the first TLS connection.
void vr_log_available_tls_ciphers(const std::string &ctx);

// For DTLS-SRTP: the SRTP suites ("*" = has a DTLS-SRTP profile) and the
// ciphers the DTLS handshake can use ("*" = usable with pjsip's own DTLS
// certificate). Called when an action enables DTLS-SRTP.
void vr_log_available_dtls_ciphers(const std::string &ctx);

#endif
