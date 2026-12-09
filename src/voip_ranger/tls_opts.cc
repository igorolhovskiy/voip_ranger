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

#include "tls_opts.hh"
#include "log.h"
#include "util.hh"

#include <pjlib.h>
#include <pj/ssl_sock.h>
#include <pjsip/sip_transport_tls.h>
#include <pjmedia/transport_srtp.h>

#include <openssl/ssl.h>
#include <openssl/objects.h>

#include <atomic>

namespace {

	std::string trim(const std::string &s) {
		size_t b = s.find_first_not_of(" \t\r\n");
		if (b == std::string::npos) return "";
		size_t e = s.find_last_not_of(" \t\r\n");
		return s.substr(b, e - b + 1);
	}

	std::string lower(std::string s) {
		vr::tolower(s);
		return s;
	}

	// Splits on any character of seps, trims each item, drops empty items.
	std::vector<std::string> split(const std::string &val, const std::string &seps) {
		std::vector<std::string> out;
		size_t start = 0;
		while (start <= val.size()) {
			size_t end = val.find_first_of(seps, start);
			if (end == std::string::npos) end = val.size();
			std::string item = trim(val.substr(start, end - start));
			if (!item.empty()) out.push_back(item);
			start = end + 1;
		}
		return out;
	}

	std::string join(const std::vector<std::string> &items, const std::string &sep) {
		std::string out;
		for (const auto &item : items) {
			if (!out.empty()) out += sep;
			out += item;
		}
		return out;
	}

	// True the first time it is called with a given flag.
	bool first_time(std::atomic<bool> &flag) {
		return !flag.exchange(true);
	}

	// --- TLS ---

	// PJSIP's cipher list also holds OpenSSL keywords that are not ciphers.
	bool is_pseudo_cipher(const std::string &name) {
		return name.empty() || name[0] == '@' || name == "DEFAULT";
	}

	// TLS 1.3 suite names in OpenSSL start with "TLS_".
	bool is_tls13_cipher(const char *name) {
		return name && std::string(name).compare(0, 4, "TLS_") == 0;
	}

	std::string proto_name(unsigned bit) {
		switch (bit) {
			case PJ_SSL_SOCK_PROTO_SSL2:   return "SSLv2";
			case PJ_SSL_SOCK_PROTO_SSL3:   return "SSLv3";
			case PJ_SSL_SOCK_PROTO_TLS1:   return "TLSv1";
			case PJ_SSL_SOCK_PROTO_TLS1_1: return "TLSv1.1";
			case PJ_SSL_SOCK_PROTO_TLS1_2: return "TLSv1.2";
			case PJ_SSL_SOCK_PROTO_TLS1_3: return "TLSv1.3";
			default: return "";
		}
	}

	// Ciphers the DTLS-SRTP handshake can use, built the way pjmedia's
	// transport_srtp_dtls.c sets up its context. "*" marks the suites that
	// match the key type of pjsip's own DTLS certificate.
	std::vector<std::string> dtls_cipher_names() {
		const int cert_auth = PJMEDIA_SRTP_DTLS_USE_EC_KEY ? NID_auth_ecdsa : NID_auth_rsa;
		std::vector<std::string> out;

		SSL_CTX *ssl_ctx = SSL_CTX_new(DTLS_method());
		if (!ssl_ctx) return out;
		SSL *ssl = nullptr;
		if (SSL_CTX_set_cipher_list(ssl_ctx, PJMEDIA_SRTP_DTLS_OSSL_CIPHERS) == 1)
			ssl = SSL_new(ssl_ctx);
		if (ssl) {
			// Only the suites valid for DTLS at the current security level.
			STACK_OF(SSL_CIPHER) *ciphers = SSL_get1_supported_ciphers(ssl);
			for (int i = 0; ciphers && i < sk_SSL_CIPHER_num(ciphers); ++i) {
				const SSL_CIPHER *c = sk_SSL_CIPHER_value(ciphers, i);
				std::string name = SSL_CIPHER_get_name(c);
				if (SSL_CIPHER_get_auth_nid(c) == cert_auth) name += "*";
				out.push_back(name);
			}
			sk_SSL_CIPHER_free(ciphers);
			SSL_free(ssl);
		}
		SSL_CTX_free(ssl_ctx);
		return out;
	}

	// --- SRTP ---

	// SRTP suites compiled into this build, in PJSIP's offer order.
	std::vector<std::string> srtp_suite_names() {
		pjmedia_srtp_crypto suites[32];
		unsigned count = PJ_ARRAY_SIZE(suites);
		if (pjmedia_srtp_enum_crypto(&count, suites) != PJ_SUCCESS) count = 0;
		std::vector<std::string> out;
		for (unsigned i = 0; i < count; ++i)
			out.push_back(std::string(suites[i].name.ptr, suites[i].name.slen));
		return out;
	}

	// Suites with a DTLS-SRTP (use_srtp) profile, see transport_srtp_dtls.c.
	bool has_dtls_profile(const std::string &suite) {
		return suite == "AES_CM_128_HMAC_SHA1_80" || suite == "AES_CM_128_HMAC_SHA1_32" ||
		       suite == "AEAD_AES_128_GCM" || suite == "AEAD_AES_256_GCM";
	}

} // namespace

// --- TLS ciphers -----------------------------------------------------------

bool vr_parse_tls_ciphers(const std::string &val, std::vector<int> &ids, std::string &err) {
	ids.clear();
	std::vector<std::string> names = split(val, ":,");
	if (names.empty()) {
		err = "empty TLS cipher list";
		return false;
	}
	for (const auto &name : names) {
		if (is_pseudo_cipher(name)) {
			err = "'" + name + "' is not a TLS cipher (OpenSSL keywords such as DEFAULT or @SECLEVEL are not supported)";
			ids.clear();
			return false;
		}
		pj_ssl_cipher id = pj_ssl_cipher_id(name.c_str());
		if (id == PJ_TLS_UNKNOWN_CIPHER || !pj_ssl_cipher_is_supported(id)) {
			err = "unknown or unsupported TLS cipher '" + name + "' (see --tls-list-ciphers)";
			ids.clear();
			return false;
		}
		ids.push_back((int)id);
	}
	return true;
}

std::vector<std::string> vr_tls_available_cipher_names() {
	pj_ssl_cipher ids[1024];
	unsigned count = PJ_ARRAY_SIZE(ids);
	std::vector<std::string> out;
	if (pj_ssl_cipher_get_availables(ids, &count) != PJ_SUCCESS) return out;
	for (unsigned i = 0; i < count; ++i) {
		const char *name = pj_ssl_cipher_name(ids[i]);
		if (name && !is_pseudo_cipher(name)) out.push_back(name);
	}
	return out;
}

std::string vr_tls_cipher_names(const std::vector<int> &ids) {
	if (ids.empty()) return "default";
	std::vector<std::string> names;
	for (int id : ids) {
		const char *name = pj_ssl_cipher_name((pj_ssl_cipher)id);
		names.push_back(name ? name : std::to_string(id));
	}
	return join(names, ":");
}

void vr_tls_warn_combination(const std::string &ctx, const std::vector<int> &ids, unsigned proto) {
	if (ids.empty()) return;
	bool has13 = false, has12 = false;
	for (int id : ids) {
		if (is_tls13_cipher(pj_ssl_cipher_name((pj_ssl_cipher)id))) has13 = true;
		else has12 = true;
	}
	if ((proto & PJ_SSL_SOCK_PROTO_TLS1_3) && !has13) {
		LOG(logWARNING) << ctx << ": TLS 1.3 is allowed but the cipher list has no TLS 1.3 suite (TLS_*): "
		                << "TLS 1.3 will use its default suites";
	}
	if ((proto & PJ_SSL_SOCK_PROTO_TLS1_2) && !has12) {
		LOG(logWARNING) << ctx << ": TLS 1.2 is allowed but the cipher list has only TLS 1.3 suites (TLS_*): "
		                << "TLS 1.2 will use OpenSSL's default cipher list";
	}
}

// --- TLS versions ----------------------------------------------------------

bool vr_parse_tls_version(const std::string &val, unsigned &proto, std::string &err) {
	proto = 0;
	for (std::string tok : split(lower(val), ",")) {
		bool and_newer = tok.back() == '+';
		if (and_newer) tok = trim(tok.substr(0, tok.size() - 1));

		unsigned bit;
		if (tok == "tlsv1_2") {
			bit = PJ_SSL_SOCK_PROTO_TLS1_2;
		} else if (tok == "tlsv1_3") {
			bit = PJ_SSL_SOCK_PROTO_TLS1_3;
		} else if (tok == "tlsv1" || tok == "tlsv1_0" || tok == "tlsv1_1" ||
		           tok == "sslv2" || tok == "sslv3" || tok == "sslv23") {
			err = "tls_version '" + val + "': TLS 1.0/1.1 (and SSL) are not supported, "
			      "TLS 1.2 is the lowest supported version";
			return false;
		} else {
			err = "tls_version '" + val + "': unknown version '" + tok +
			      "' (valid: tlsv1_2, tlsv1_3, optionally with a '+' suffix)";
			return false;
		}

		proto |= bit;
		if (and_newer) {
			for (unsigned b = bit << 1; b <= PJ_SSL_SOCK_PROTO_TLS1_3; b <<= 1) proto |= b;
		}
	}
	if (proto == 0) {
		err = "empty tls_version";
		return false;
	}
	return true;
}

unsigned vr_tls_default_proto() {
	return PJSIP_SSL_DEFAULT_PROTO;
}

std::string vr_tls_proto_str(unsigned proto) {
	if (proto == 0) return "default";
	std::vector<std::string> names;
	for (unsigned b = PJ_SSL_SOCK_PROTO_SSL2; b <= PJ_SSL_SOCK_PROTO_TLS1_3; b <<= 1) {
		if (proto & b) names.push_back(proto_name(b));
	}
	return join(names, ",");
}

std::string vr_tls_negotiated_version(unsigned proto_mask, const std::string &cipher) {
	if (proto_mask == 0) proto_mask = PJSIP_SSL_DEFAULT_PROTO;
	bool single_version = (proto_mask & (proto_mask - 1)) == 0;
	if (single_version) return proto_name(proto_mask);
	if (is_tls13_cipher(cipher.c_str())) return "TLSv1.3";
	if (proto_mask & PJ_SSL_SOCK_PROTO_TLS1_2) return "TLSv1.2";
	return "";
}

// --- SRTP crypto suites ----------------------------------------------------

bool vr_parse_srtp_crypto(const std::string &val, std::vector<std::string> &names, std::string &err) {
	names.clear();
	std::vector<std::string> items = split(val, ":,");
	if (items.empty()) {
		err = "empty srtp_crypto list";
		return false;
	}
	const std::vector<std::string> suites = srtp_suite_names();
	for (const auto &item : items) {
		bool found = false;
		for (const auto &suite : suites) {
			if (lower(suite) == lower(item)) {
				names.push_back(suite);
				found = true;
				break;
			}
		}
		if (!found) {
			err = "unknown srtp_crypto suite '" + item + "' (valid: " + join(suites, ", ") + ")";
			names.clear();
			return false;
		}
	}
	return true;
}

bool vr_srtp_crypto_has_dtls_profile(const std::vector<std::string> &names) {
	for (const auto &name : names) {
		if (has_dtls_profile(name)) return true;
	}
	return false;
}

// --- Debug listings --------------------------------------------------------

void vr_log_available_tls_ciphers(const std::string &ctx) {
	static std::atomic<bool> logged {false};
	if (!first_time(logged)) return;
	LOG(logDEBUG) << ctx << ": TLS ciphers available: " << join(vr_tls_available_cipher_names(), ":");
}

void vr_log_available_dtls_ciphers(const std::string &ctx) {
	static std::atomic<bool> logged {false};
	if (!first_time(logged)) return;
	std::vector<std::string> suites = srtp_suite_names();
	for (auto &suite : suites) {
		if (has_dtls_profile(suite)) suite += "*";
	}
	LOG(logDEBUG) << ctx << ": DTLS-SRTP suites available (* = DTLS-SRTP profile): " << join(suites, ",");
	LOG(logDEBUG) << ctx << ": DTLS ciphers available (* = usable with pjsip's own DTLS certificate): "
	              << join(dtls_cipher_names(), ":");
}
