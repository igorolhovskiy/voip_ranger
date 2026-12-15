/*
 * Copyright (C) 2016-2026 Julien Chavanton <jchavanton@gmail.com>, Ihor Olkhovskyi <ihor@provoip.org>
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
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA~
 */

#include "voip_ranger.hh"
#include "action.hh"
#include "util.hh"
#include "tls_opts.hh"
#include "string.h"
#include <pjsua2/presence.hpp>
#include <pjsua-lib/pjsua.h>
#include <stdexcept>
#include <cctype>

void filter_accountname(std::string *str) {
	size_t index = 0;
	while (true) {
		index = str->find("@", index);
		if (index == std::string::npos) break;
		str->replace(index, 1, "_");
		index += 1;
	}
	index = 0;
	while (true) {
		index = str->find(";", index);
		if (index == std::string::npos) break;
		str->replace(index, 1, "-");
		index += 1;
	}
}

// Safe string-to-integer conversion with input validation
int safe_atoi(const char* str, int default_value) {
	if (!str || *str == '\0') {
		LOG(logERROR) << "safe_atoi: null or empty string provided, using default value: " << default_value;
		return default_value;
	}

	// Check if string contains only digits (and optional leading +/-)
	const char* p = str;
	if (*p == '+' || *p == '-') p++;
	if (*p == '\0') {
		LOG(logERROR) << "safe_atoi: invalid string '" << str << "', using default value: " << default_value;
		return default_value;
	}

	while (*p) {
		if (!std::isdigit(*p)) {
			LOG(logERROR) << "safe_atoi: invalid character in string '" << str << "', using default value: " << default_value;
			return default_value;
		}
		p++;
	}

	try {
		long result = std::strtol(str, nullptr, 10);
		if (result > INT_MAX || result < INT_MIN) {
			LOG(logERROR) << "safe_atoi: value '" << str << "' out of int range, using default value: " << default_value;
			return default_value;
		}
		return static_cast<int>(result);
	} catch (const std::exception& e) {
		LOG(logERROR) << "safe_atoi: conversion failed for '" << str << "', using default value: " << default_value;
		return default_value;
	}
}

// Safe string prefix comparison with bounds checking
bool safe_string_starts_with(const std::string& str, const std::string& prefix) {
	if (str.length() < prefix.length()) {
		return false;
	}
	return str.substr(0, prefix.length()) == prefix;
}

bool is_env_ref(const std::string& val) {
	return safe_string_starts_with(val, "VR_ENV_")
		|| safe_string_starts_with(val, "VP_ENV_");
}

// Input sanitization for string parameters - remove control characters
std::string sanitize_string_param(const std::string& input, size_t max_length) {
	std::string result;
	result.reserve(std::min(input.length(), max_length));

	for (size_t i = 0; i < input.length() && result.length() < max_length; ++i) {
		char c = input[i];
		// Allow printable ASCII characters, space, and common extended characters
		if ((c >= 32 && c <= 126) || c == '\t') {
			result += c;
		}
		// Skip control characters and other potentially dangerous characters
	}

	return result;
}

// Safe string-to-float conversion with input validation
float safe_atof(const char* str, float default_value) {
	if (!str || *str == '\0') {
		LOG(logERROR) << "safe_atof: null or empty string provided, using default value: " << default_value;
		return default_value;
	}

	// Basic validation for float format
	const char* p = str;
	if (*p == '+' || *p == '-') p++;
	bool has_digit = false;
	bool has_dot = false;

	while (*p) {
		if (std::isdigit(*p)) {
			has_digit = true;
		} else if (*p == '.' && !has_dot) {
			has_dot = true;
		} else {
			LOG(logERROR) << "safe_atof: invalid character in string '" << str << "', using default value: " << default_value;
			return default_value;
		}
		p++;
	}

	if (!has_digit) {
		LOG(logERROR) << "safe_atof: no digits found in string '" << str << "', using default value: " << default_value;
		return default_value;
	}

	try {
		char* endptr;
		float result = std::strtof(str, &endptr);
		if (*endptr != '\0') {
			LOG(logERROR) << "safe_atof: invalid characters after number in '" << str << "', using default value: " << default_value;
			return default_value;
		}
		return result;
	} catch (const std::exception& e) {
		LOG(logERROR) << "safe_atof: conversion failed for '" << str << "', using default value: " << default_value;
		return default_value;
	}
}

namespace {

	string normalize_transport_param(const string &transport) {
		if (transport == "udp6") return "udp";
		if (transport == "tcp6") return "tcp";
		if (transport == "tls6") return "tls";
		if (transport == "sips6") return "sips";
		return transport;
	}

	bool uri_has_ipv6_host(string uri) {
		auto lt = uri.find('<');
		auto gt = uri.find('>');
		if (lt != string::npos && gt != string::npos && gt > lt) {
			uri = uri.substr(lt + 1, gt - lt - 1);
		}

		if (uri.compare(0, 5, "sips:") == 0)
			uri = uri.substr(5);
		else if (uri.compare(0, 4, "sip:") == 0)
			uri = uri.substr(4);

		auto at_pos = uri.find('@');
		if (at_pos != string::npos)
			uri = uri.substr(at_pos + 1);

		auto param_pos = uri.find(';');
		if (param_pos != string::npos)
			uri = uri.substr(0, param_pos);

		auto query_pos = uri.find('?');
		if (query_pos != string::npos)
			uri = uri.substr(0, query_pos);

		if (!uri.empty() && uri.front() == '[') {
			auto end = uri.find(']');
			if (end != string::npos) {
				auto inside = uri.substr(1, end - 1);
				return inside.find(':') != string::npos;
			}
		}

		return std::count(uri.begin(), uri.end(), ':') >= 2;
	}

	TransportId select_transport_id(const Config *config, const string &transport, const string &target_uri) {
		string transport_lc = transport;
		vr::tolower(transport_lc);
		bool target_is_v6 = uri_has_ipv6_host(target_uri);

		if (transport_lc == "udp6") return config->transport_id_udp6;
		if (transport_lc == "tcp6") return config->transport_id_tcp6;
		if (transport_lc == "tls6" || transport_lc == "sips6") return config->transport_id_tls6;

		if (transport_lc == "udp") return target_is_v6 ? config->transport_id_udp6 : config->transport_id_udp;
		if (transport_lc == "tcp") return target_is_v6 ? config->transport_id_tcp6 : config->transport_id_tcp;
		if (transport_lc == "tls" || transport_lc == "sips")
			return target_is_v6 ? config->transport_id_tls6 : config->transport_id_tls;

		return -1;
	}

	bool is_ipv6_transport(const string &transport) {
      	string transport_lc = transport;
      	vr::tolower(transport_lc);
      	return transport_lc == "udp6" || transport_lc == "tcp6" ||
               transport_lc == "tls6" || transport_lc == "sips6";
    }

	bool is_tls_transport(string transport) {
		vr::tolower(transport);
		return transport == "tls" || transport == "tls6" || transport == "sips" || transport == "sips6";
	}

	// Per-action TLS / SRTP crypto settings (tls_ciphers, tls_version,
	// srtp_crypto). Each TLS setting is resolved on its own: the action
	// attribute, else the command-line option, else the PJSIP default.
	struct SecOpts {
		bool ciphers_given {false};
		bool version_given {false};
		bool srtp_crypto_given {false};
		std::vector<int> tls_ciphers;          // resolved
		unsigned tls_proto {0};                // resolved, never 0
		std::vector<std::string> srtp_crypto;  // as given; empty = all suites
		bool tls_given() const { return ciphers_given || version_given; }
	};

	// Validates the attributes. Returns false (err set) on an invalid value;
	// the caller must then FAIL the action.
	bool parse_sec_opts(const string &ctx, const Config *config, const string &transport, const string &srtp,
	                    const string &tls_ciphers, const string &tls_version, const string &srtp_crypto,
	                    SecOpts &o, string &err) {
		o.tls_ciphers = config->tls_cfg.ciphers;
		o.tls_proto = config->tls_default_proto();

		if (!tls_ciphers.empty() || !tls_version.empty()) {
			if (!is_tls_transport(transport)) {
				LOG(logWARNING) << ctx << ": tls_ciphers/tls_version ignored, transport is not tls/tls6/sips/sips6 [" << transport << "]";
			} else {
				if (!tls_ciphers.empty()) {
					if (!vr_parse_tls_ciphers(tls_ciphers, o.tls_ciphers, err)) {
						err = "tls_ciphers: " + err;
						return false;
					}
					o.ciphers_given = true;
				}
				if (!tls_version.empty()) {
					if (!vr_parse_tls_version(tls_version, o.tls_proto, err)) {
						err = "tls_version: " + err;
						return false;
					}
					o.version_given = true;
				}
				LOG(logINFO) << ctx << ": TLS ciphers[" << vr_tls_cipher_names(o.tls_ciphers)
				             << "] versions[" << vr_tls_proto_str(o.tls_proto) << "]";
				vr_tls_warn_combination(ctx, o.tls_ciphers, o.tls_proto);
			}
		}

		if (!srtp_crypto.empty()) {
			if (!vr_parse_srtp_crypto(srtp_crypto, o.srtp_crypto, err)) {
				err = "srtp_crypto: " + err;
				return false;
			}
			o.srtp_crypto_given = true;
			string srtp_lc = srtp;
			vr::tolower(srtp_lc);
			bool sdes = srtp_lc.find("sdes") != string::npos;
			bool dtls = srtp_lc.find("dtls") != string::npos;
			if (!sdes && !dtls) {
				LOG(logWARNING) << ctx << ": srtp_crypto has no effect without sdes or dtls in srtp [" << srtp << "]";
			}
			if (dtls && !vr_srtp_crypto_has_dtls_profile(o.srtp_crypto)) {
				LOG(logWARNING) << ctx << ": DTLS-SRTP cannot be negotiated with srtp_crypto [" << srtp_crypto
				                << "]: none of the suites has a DTLS-SRTP profile (AES_CM_128_HMAC_SHA1_80/32, AEAD_AES_128_GCM, AEAD_AES_256_GCM)";
			}
		}
		return true;
	}

	// Maps a default TLS transport to the one matching the action's TLS
	// settings; non-TLS transports and actions without TLS settings pass through.
	TransportId select_sec_transport(Config *config, TransportId id, const SecOpts &o) {
		if (id == -1 || !o.tls_given()) return id;
		if (id != config->transport_id_tls && id != config->transport_id_tls6) return id;
		return config->getTlsTransport(o.tls_ciphers, o.tls_proto, id == config->transport_id_tls6);
	}

	void apply_srtp_crypto(const string &ctx, AccountConfig &acc_cfg, const SecOpts &o) {
		if (!o.srtp_crypto_given) return;
		acc_cfg.mediaConfig.srtpOpt.cryptos.clear();
		string names;
		for (const auto &name : o.srtp_crypto) {
			SrtpCrypto c;
			c.name = name;
			c.flags = 0;
			acc_cfg.mediaConfig.srtpOpt.cryptos.push_back(c);
			names += (names.empty() ? "" : ",") + name;
		}
		LOG(logINFO) << ctx << " SRTP crypto suites: " << names;
	}

	void store_sec_opts(TestAccount *acc, const SecOpts &o) {
		acc->sec_opts_set = true;
		acc->tls_ciphers = o.tls_ciphers;
		acc->tls_proto = o.tls_proto;
		acc->srtp_crypto = o.srtp_crypto;
	}

	// The action reuses an existing account whose settings win: warn about
	// any given value that differs from them.
	void warn_reused_account(const string &ctx, const Config *config, const TestAccount *acc, const SecOpts &o) {
		std::vector<int> ciphers = acc->sec_opts_set ? acc->tls_ciphers : config->tls_cfg.ciphers;
		unsigned proto = acc->sec_opts_set ? acc->tls_proto : config->tls_default_proto();
		std::vector<std::string> cryptos;
		if (acc->sec_opts_set) cryptos = acc->srtp_crypto;

		if (o.ciphers_given && o.tls_ciphers != ciphers) {
			LOG(logWARNING) << ctx << ": tls_ciphers ignored, the existing account [" << acc->account_name
			                << "] keeps ciphers[" << vr_tls_cipher_names(ciphers) << "]";
		}
		if (o.version_given && o.tls_proto != proto) {
			LOG(logWARNING) << ctx << ": tls_version ignored, the existing account [" << acc->account_name
			                << "] keeps versions[" << vr_tls_proto_str(proto) << "]";
		}
		if (o.srtp_crypto_given && o.srtp_crypto != cryptos) {
			string names;
			for (const auto &n : cryptos) names += (names.empty() ? "" : ",") + n;
			LOG(logWARNING) << ctx << ": srtp_crypto ignored, the existing account [" << acc->account_name
			                << "] keeps srtp_crypto[" << (names.empty() ? "default" : names) << "]";
		}
	}

	// Report an action that cannot run as a FAILed test.
	void fail_action(Config *config, const string &type, const string &label,
	                 const string &from, const string &to, const string &reason) {
		LOG(logERROR) << type << ": " << reason;
		Test *test = new Test(config, type);
		test->label = label;
		test->local_user = from;
		test->remote_user = to;
		test->result_cause_code = 0;
		test->reason = reason;
		test->update_result();
	}

	void apply_ipv6_account_config(AccountConfig &acc_cfg, const Config *config, const string &target_uri, const string &transport = "") {
		bool explicit_ipv6_transport = is_ipv6_transport(transport);
		bool ipv6_target = uri_has_ipv6_host(target_uri);

		if (!ipv6_target && !explicit_ipv6_transport) {
			return;
		}
		if (explicit_ipv6_transport) {
			LOG(logINFO) << __FUNCTION__ << ": Enabling IPv6 transport and media";

			acc_cfg.mediaConfig.ipv6Use = PJSUA_IPV6_ENABLED_PREFER_IPV6;
		} else {
			LOG(logINFO) << __FUNCTION__ << ": Enabling IPv6 transport and IPv4 media";

			acc_cfg.mediaConfig.ipv6Use = PJSUA_IPV6_ENABLED_PREFER_IPV4;
		}

		if (!config->ip_cfg.bound_address.empty()) {
			acc_cfg.mediaConfig.transportConfig.boundAddress = config->ip_cfg.bound_address;
		}
		if (!config->ip_cfg.public_address.empty()) {
			acc_cfg.mediaConfig.transportConfig.publicAddress = config->ip_cfg.public_address;
		}
	}
} // namespace

Action::Action(Config *cfg) : config{cfg} {
	init_actions_params();
	std::cout<<"Prepared for Action!\n";
}

vector<ActionParam> Action::get_params(string name) {
	if (name.compare("call") == 0) return do_call_params;
	else if (name.compare("register") == 0) return do_register_params;
	else if (name.compare("wait") == 0) return do_wait_params;
	else if (name.compare("accept") == 0) return do_accept_params;
	else if (name.compare("codec") == 0) return do_codec_params;
	else if (name.compare("turn") == 0) return do_turn_params;
	else if (name.compare("message") == 0) return do_message_params;
	else if (name.compare("accept_message") == 0) return do_accept_message_params;
	else if (name.compare("bxfer") == 0) return do_bxfer_params;
	else if (name.compare("subscribe") == 0) return do_subscribe_params;
	else if (name.compare("hold") == 0) return do_hold_params;
	else if (name.compare("unhold") == 0) return do_unhold_params;
	vector<ActionParam> empty_params;
	return empty_params;
}

string Action::get_env(string env) {
	if (const char* val = std::getenv(env.c_str())) {
		std::string s(val);
		return s;
	} else {
		return "";
	}
}

bool Action::set_param(ActionParam &param, const char *val) {
	bool subst {false};

	if (!val) {
		return false;
	}

	LOG(logINFO) <<__FUNCTION__<< " param name:" << param.name << " val:" << val;

	// Safe string comparison with length validation
	if (is_env_ref(val)) {
		LOG(logINFO) << __FUNCTION__ << ": " << param.name << " " << val << " substitution override:" << get_env(val);

		subst = true;
	}

	if (param.type == APType::apt_bool) {
		// Keep get_env()'s temporary alive for the full expression (unlike
		// storing .c_str() in tmp_val, which dangles after the statement).
		if (subst) {
			param.b_val = stob(get_env(val));
		} else {
			param.b_val = stob(val);
		}
	} else if (param.type == APType::apt_integer) {
		if (subst) {
			param.i_val = safe_atoi(get_env(val).c_str());
		} else {
			param.i_val = safe_atoi(val);
		}
	} else if (param.type == APType::apt_float) {
		if (subst) {
			param.f_val = safe_atof(get_env(val).c_str());
		} else {
			param.f_val = safe_atof(val);
		}
	} else {
		// String parameters - apply input sanitization
		if (subst) {
			param.s_val = sanitize_string_param(get_env(val));
		} else {
		    param.s_val = sanitize_string_param(std::string(val));
		}
	}
	return true;
}

bool Action::set_param_by_name(vector<ActionParam> *params, const string& name, const char *val) {
	for (auto &param : *params) {
		if (param.name.compare(name) == 0) {
			return set_param(param, val);
		}
	}
	return false;
}

void Action::init_actions_params() {
	// do_call
	do_call_params.push_back(ActionParam("caller", true, APType::apt_string));
	do_call_params.push_back(ActionParam("from", true, APType::apt_string));
	do_call_params.push_back(ActionParam("callee", true, APType::apt_string));
	do_call_params.push_back(ActionParam("to_uri", true, APType::apt_string));
	do_call_params.push_back(ActionParam("label", false, APType::apt_string));
	do_call_params.push_back(ActionParam("username", false, APType::apt_string));
	do_call_params.push_back(ActionParam("auth_username", false, APType::apt_string));
	do_call_params.push_back(ActionParam("password", false, APType::apt_string));
	do_call_params.push_back(ActionParam("realm", false, APType::apt_string));
	do_call_params.push_back(ActionParam("transport", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("wait_until", false, APType::apt_string));
	do_call_params.push_back(ActionParam("max_duration", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("call_count", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("call_interval_ms", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("max_ring_duration", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("expected_duration", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("expected_duration", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_setup_duration", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("expected_setup_duration", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_codec", false, APType::apt_string));
	do_call_params.push_back(ActionParam("min_mos", false, APType::apt_float));
	do_call_params.push_back(ActionParam("rtp_stats", false, APType::apt_bool));
	do_call_params.push_back(ActionParam("late_start", false, APType::apt_bool));
	do_call_params.push_back(ActionParam("srtp", false, APType::apt_string));
	do_call_params.push_back(ActionParam("srtp_crypto", false, APType::apt_string));
	do_call_params.push_back(ActionParam("tls_ciphers", false, APType::apt_string));
	do_call_params.push_back(ActionParam("tls_version", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_tls_version", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_tls_cipher", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_srtp_crypto", false, APType::apt_string));
	do_call_params.push_back(ActionParam("force_contact", false, APType::apt_string));
	do_call_params.push_back(ActionParam("hangup", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("early_cancel", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("re_invite_interval", false, APType::apt_integer));
	do_call_params.push_back(ActionParam("play", false, APType::apt_string));
	do_call_params.push_back(ActionParam("record", false, APType::apt_string));
	do_call_params.push_back(ActionParam("record_early", false, APType::apt_bool));
	do_call_params.push_back(ActionParam("play_dtmf", false, APType::apt_string));
	do_call_params.push_back(ActionParam("expected_dtmf", false, APType::apt_string));
	do_call_params.push_back(ActionParam("timer", false, APType::apt_string));
	do_call_params.push_back(ActionParam("proxy", false, APType::apt_string));
	do_call_params.push_back(ActionParam("disable_turn", false, APType::apt_bool));
	do_call_params.push_back(ActionParam("contact_uri_params", false, APType::apt_string));
	do_call_params.push_back(ActionParam("require_100rel", false, APType::apt_string));
	// Incoming REFER handling (default: pjsua executes the transfer).
	do_call_params.push_back(ActionParam("process_transfers", false, APType::apt_bool, "", 0, 0.0, true));
	do_call_params.push_back(ActionParam("refer_reply_code", false, APType::apt_integer, "", 202));
	do_call_params.push_back(ActionParam("refer_notify_status", false, APType::apt_integer, "", 200));
	// do_register
	do_register_params.push_back(ActionParam("transport", false, APType::apt_string));
	do_register_params.push_back(ActionParam("label", false, APType::apt_string));
	do_register_params.push_back(ActionParam("registrar", false, APType::apt_string));
	do_register_params.push_back(ActionParam("proxy", false, APType::apt_string));
	do_register_params.push_back(ActionParam("realm", false, APType::apt_string));
	do_register_params.push_back(ActionParam("username", false, APType::apt_string));
	do_register_params.push_back(ActionParam("auth_username", false, APType::apt_string));
	do_register_params.push_back(ActionParam("account", false, APType::apt_string));
	do_register_params.push_back(ActionParam("aor", false, APType::apt_string));
	do_register_params.push_back(ActionParam("password", false, APType::apt_string));
	do_register_params.push_back(ActionParam("unregister", false, APType::apt_bool));
	do_register_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer));
	do_register_params.push_back(ActionParam("reg_id", false, APType::apt_string));
	do_register_params.push_back(ActionParam("instance_id", false, APType::apt_string));
	do_register_params.push_back(ActionParam("srtp", false, APType::apt_string));
	do_register_params.push_back(ActionParam("srtp_crypto", false, APType::apt_string));
	do_register_params.push_back(ActionParam("tls_ciphers", false, APType::apt_string));
	do_register_params.push_back(ActionParam("tls_version", false, APType::apt_string));
	do_register_params.push_back(ActionParam("expected_tls_version", false, APType::apt_string));
	do_register_params.push_back(ActionParam("expected_tls_cipher", false, APType::apt_string));
	do_register_params.push_back(ActionParam("expected_srtp_crypto", false, APType::apt_string));
	do_register_params.push_back(ActionParam("rewrite_contact", true, APType::apt_bool));
	do_register_params.push_back(ActionParam("disable_turn", false, APType::apt_bool));
	do_register_params.push_back(ActionParam("contact_uri_params", false, APType::apt_string));
	do_register_params.push_back(ActionParam("require_100rel", false, APType::apt_string));
	// do_accept
	do_accept_params.push_back(ActionParam("match_account", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("match_from", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("transport", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("label", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("cancel", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("max_duration", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("ring_duration", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("expected_duration", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("expected_duration", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_setup_duration", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("expected_setup_duration", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_codec", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("response_delay", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("early_media", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("wait_until", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("hangup", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("re_invite_interval", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("min_mos", false, APType::apt_float));
	do_accept_params.push_back(ActionParam("rtp_stats", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("late_start", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("srtp", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("srtp_crypto", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("tls_ciphers", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("tls_version", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_tls_version", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_tls_cipher", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_srtp_crypto", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("force_contact", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("play", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("record", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("record_early", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("code", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("call_count", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("reason", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("play_dtmf", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("expected_dtmf", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("timer", false, APType::apt_string));
	do_accept_params.push_back(ActionParam("fail_on_accept", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("disable_turn", false, APType::apt_bool));
	do_accept_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer));
	do_accept_params.push_back(ActionParam("require_100rel", false, APType::apt_string));
	// Incoming REFER handling (default: pjsua executes the transfer).
	do_accept_params.push_back(ActionParam("process_transfers", false, APType::apt_bool, "", 0, 0.0, true));
	do_accept_params.push_back(ActionParam("refer_reply_code", false, APType::apt_integer, "", 202));
	do_accept_params.push_back(ActionParam("refer_notify_status", false, APType::apt_integer, "", 200));
	// do_wait
	do_wait_params.push_back(ActionParam("ms", false, APType::apt_integer));
	do_wait_params.push_back(ActionParam("complete", false, APType::apt_bool));
	// do_codec
	do_codec_params.push_back(ActionParam("priority", false, APType::apt_integer));
	do_codec_params.push_back(ActionParam("enable", false, APType::apt_string));
	do_codec_params.push_back(ActionParam("disable", false, APType::apt_string));
	// do_turn
	do_turn_params.push_back(ActionParam("enabled", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("server", false, APType::apt_string));
	do_turn_params.push_back(ActionParam("username", false, APType::apt_string));
	do_turn_params.push_back(ActionParam("password", false, APType::apt_string));
	do_turn_params.push_back(ActionParam("password_hashed", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("stun_only", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("sip_stun_use", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("media_stun_use", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("disable_ice", false, APType::apt_bool));
	do_turn_params.push_back(ActionParam("ice_trickle", false, APType::apt_bool));
	// do_message
	do_message_params.push_back(ActionParam("from", true, APType::apt_string));
	do_message_params.push_back(ActionParam("to_uri", true, APType::apt_string));
	do_message_params.push_back(ActionParam("text", true, APType::apt_string));
	do_message_params.push_back(ActionParam("username", true, APType::apt_string));
	do_message_params.push_back(ActionParam("password", true, APType::apt_string));
	do_message_params.push_back(ActionParam("transport", false, APType::apt_string));
	do_message_params.push_back(ActionParam("tls_ciphers", false, APType::apt_string));
	do_message_params.push_back(ActionParam("tls_version", false, APType::apt_string));
	do_message_params.push_back(ActionParam("realm", false, APType::apt_string));
	do_message_params.push_back(ActionParam("label", true, APType::apt_string));
	do_message_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer));
	// do_accept_message
	do_accept_message_params.push_back(ActionParam("account", false, APType::apt_string));
	do_accept_message_params.push_back(ActionParam("transport", false, APType::apt_string));
	do_accept_message_params.push_back(ActionParam("tls_ciphers", false, APType::apt_string));
	do_accept_message_params.push_back(ActionParam("tls_version", false, APType::apt_string));
	do_accept_message_params.push_back(ActionParam("label", false, APType::apt_string));
	do_accept_message_params.push_back(ActionParam("message_count", false, APType::apt_integer));
	// do_bxfer
	do_bxfer_params.push_back(ActionParam("caller", true, APType::apt_string));
	do_bxfer_params.push_back(ActionParam("to_uri", true, APType::apt_string));
	do_bxfer_params.push_back(ActionParam("label", false, APType::apt_string));
	do_bxfer_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer, "", 200));
	// do_subscribe
	do_subscribe_params.push_back(ActionParam("caller", true, APType::apt_string));
	do_subscribe_params.push_back(ActionParam("to_uri", false, APType::apt_string));
	do_subscribe_params.push_back(ActionParam("event", false, APType::apt_string, "presence"));
	do_subscribe_params.push_back(ActionParam("expires", false, APType::apt_integer, "", 300));
	do_subscribe_params.push_back(ActionParam("label", false, APType::apt_string, "subscribe"));
	do_subscribe_params.push_back(ActionParam("expected_cause_code", false, APType::apt_integer, "", 200));
	do_subscribe_params.push_back(ActionParam("expected_notify_events", false, APType::apt_string));
	// do_hold
	do_hold_params.push_back(ActionParam("caller", true, APType::apt_string));
	// do_unhold
	do_unhold_params.push_back(ActionParam("caller", true, APType::apt_string));
}

void setTurnConfigAccount(AccountConfig &acc_cfg, Config *cfg, bool disable_turn) {
	if (!cfg) {
		LOG(logERROR) <<__FUNCTION__<<" Config pointer is null";
		return;
	}

	turn_config_t *turn_config = &cfg->turn_config;

	if (!turn_config->enabled) {
		LOG(logINFO) <<__FUNCTION__<<" STUN/TURN/ICE: config globally disabled" << std::endl;

		acc_cfg.natConfig.turnEnabled = false;
		acc_cfg.natConfig.iceEnabled = false;

		return;
	}

	if (disable_turn) {
		LOG(logINFO) <<__FUNCTION__<<" Explicitly disable STUN/TURN/ICE for this account";

		acc_cfg.natConfig.sipStunUse = PJSUA_STUN_USE_DISABLED;
		acc_cfg.natConfig.mediaStunUse = PJSUA_STUN_USE_DISABLED;
		acc_cfg.natConfig.turnEnabled = false;
		acc_cfg.natConfig.iceEnabled = false;

		return;
	}

	if (turn_config->stun_only) {
		if (turn_config->server.empty()) {
			LOG(logERROR) <<__FUNCTION__<<" STUN server string is empty";
			return;
		}

		char* srv_name_tmp = (char*)(turn_config->server).data();
		if (!srv_name_tmp) {
			LOG(logERROR) <<__FUNCTION__<<" STUN server data() returned null";
			return;
		}

		pj_str_t srv_list[] = { pj_str(srv_name_tmp) };
		pjsua_update_stun_servers(1, srv_list, 1);

		LOG(logINFO) <<__FUNCTION__<<" STUN only: pushing " << turn_config->server << " as a STUN server";

		if (!turn_config->sip_stun_use && turn_config->media_stun_use) {
			LOG(logINFO) <<__FUNCTION__<<" STUN only: enabled without SIP or Media";
		}

		if (turn_config->sip_stun_use) {
			acc_cfg.natConfig.sipStunUse = PJSUA_STUN_USE_DEFAULT;
		} else {
			acc_cfg.natConfig.sipStunUse = PJSUA_STUN_USE_DISABLED;
		}
		if (turn_config->media_stun_use) {
			acc_cfg.natConfig.mediaStunUse = PJSUA_STUN_USE_DEFAULT;
		} else {
			acc_cfg.natConfig.mediaStunUse = PJSUA_STUN_USE_DISABLED;
		}
		acc_cfg.natConfig.sdpNatRewriteUse = false;
		acc_cfg.natConfig.turnEnabled = false;

		return;
	}

	// Here we should have full TURN config
	LOG(logINFO) <<__FUNCTION__<<" STUN/TURN/ICE: enabling for this account";

	acc_cfg.natConfig.turnEnabled = true;
	acc_cfg.natConfig.iceEnabled = true;
	acc_cfg.natConfig.iceAggressiveNomination = true;
	acc_cfg.natConfig.turnServer = turn_config->server;
	acc_cfg.natConfig.turnUserName = turn_config->username;

	acc_cfg.natConfig.turnPassword = turn_config->password;
	acc_cfg.natConfig.turnPasswordType = PJ_STUN_PASSWD_PLAIN;
	if (turn_config->password_hashed) {
		acc_cfg.natConfig.turnPasswordType = PJ_STUN_PASSWD_HASHED;
	}

	// ICE for this account
	if (turn_config->disable_ice) {
		LOG(logINFO) << __FUNCTION__ << " disabling ICE for this account";

		acc_cfg.natConfig.iceEnabled = false;
	}

	if (turn_config->ice_trickle) {
		LOG(logINFO) << __FUNCTION__ << " enabling Trickle ICE for this account";

		acc_cfg.natConfig.iceTrickle = PJ_ICE_SESS_TRICKLE_FULL;
		acc_cfg.natConfig.iceAggressiveNomination = false;
	}

// ret.ice_cfg_use = PJSUA_ICE_CONFIG_USE_CUSTOM;
// ret.ice_cfg.enable_ice = natConfig.iceEnabled;
// ret.ice_cfg.ice_max_host_cands = natConfig.iceMaxHostCands;
// ret.ice_cfg.ice_opt.aggressive = natConfig.iceAggressiveNomination;
// ret.ice_cfg.ice_opt.nominated_check_delay = natConfig.iceNominatedCheckDelayMsec;
// ret.ice_cfg.ice_opt.controlled_agent_want_nom_timeout = natConfig.iceWaitNominationTimeoutMsec;
// ret.ice_cfg.ice_no_rtcp = natConfig.iceNoRtcp;
// ret.ice_cfg.ice_always_update = natConfig.iceAlwaysUpdate;
}

void Action::do_register(const vector<ActionParam> &params, const vector<ActionCheck> &checks, const SipHeaderVector &x_headers) {
	string type {"register"};
	string transport {"udp"};
	string label {};
	string registrar {};
	string proxy {};
	string realm {"*"};
	string username {};
	string auth_username {};
	string account_name {};
	string account_full_name {};
	string account_aor {};
	string password {};
	string reg_id {};
	string instance_id {};
	string srtp {};
	string srtp_crypto {};
	string tls_ciphers {};
	string tls_version {};
	string expected_tls_version {};
	string expected_tls_cipher {};
	string expected_srtp_crypto {};
	string contact_params {};
	string prack_support {"none"};
	int expected_cause_code {200};
	bool unregister {false};
	bool rewrite_contact {false};
	bool disable_turn {false};

	for (auto param : params) {
		if (param.name.compare("transport") == 0) transport = param.s_val;
		else if (param.name.compare("label") == 0) label = param.s_val;
		else if (param.name.compare("registrar") == 0) registrar = param.s_val;
		else if (param.name.compare("proxy") == 0) proxy = param.s_val;
		else if (param.name.compare("realm") == 0 && param.s_val != "") realm = param.s_val;
		else if (param.name.compare("account") == 0) account_name = param.s_val;
		else if (param.name.compare("aor") == 0) account_aor = param.s_val;
		else if (param.name.compare("username") == 0) username = param.s_val;
		else if (param.name.compare("auth_username") == 0) auth_username = param.s_val;
		else if (param.name.compare("password") == 0) password = param.s_val;
		else if (param.name.compare("reg_id") == 0) reg_id = param.s_val;
		else if (param.name.compare("instance_id") == 0) instance_id = param.s_val;
		else if (param.name.compare("unregister") == 0) unregister = param.b_val;
		else if (param.name.compare("rewrite_contact") == 0) rewrite_contact = param.b_val;
		else if (param.name.compare("expected_cause_code") == 0) expected_cause_code = param.i_val;
		else if (param.name.compare("srtp") == 0 && param.s_val.length() > 0) srtp = param.s_val;
		else if (param.name.compare("srtp_crypto") == 0) srtp_crypto = param.s_val;
		else if (param.name.compare("tls_ciphers") == 0) tls_ciphers = param.s_val;
		else if (param.name.compare("tls_version") == 0) tls_version = param.s_val;
		else if (param.name.compare("expected_tls_version") == 0) expected_tls_version = param.s_val;
		else if (param.name.compare("expected_tls_cipher") == 0) expected_tls_cipher = param.s_val;
		else if (param.name.compare("expected_srtp_crypto") == 0) expected_srtp_crypto = param.s_val;
		else if (param.name.compare("disable_turn") == 0) disable_turn = param.b_val;
		else if (param.name.compare("contact_uri_params") == 0 && param.s_val.length() > 0) contact_params = param.s_val;
		else if (param.name.compare("require_100rel") == 0 && param.s_val.length() > 0) prack_support = param.s_val;
	}

	if (username.empty() || password.empty() || registrar.empty()) {
		LOG(logERROR) << __FUNCTION__ << " missing action parameter" ;
		return;
	}
	vr::tolower(transport);
	string transport_param = normalize_transport_param(transport);

	if (account_name.empty()) {
		account_name = username;
	}
	filter_accountname(&account_name);

	if (auth_username.empty()) {
		auth_username = username;
	}
	if (account_aor.empty()) {
		account_aor = username + "@" + registrar;
	}
	// This should be just internal identifier for program
	account_full_name = account_name + "@" + registrar;

	TestAccount *acc = config->findAccount(account_full_name);

	if (unregister) {
		if (acc) {
			// We should probably create a new test ...
			if (acc->test) acc->test->type = "unregister";
			LOG(logINFO) << __FUNCTION__ << " unregister (" << account_full_name << ")";
			AccountInfo acc_inf = acc->getInfo();
			if (acc_inf.regIsActive) {
				LOG(logINFO) << __FUNCTION__ << " register is active";
				try {
					acc->setRegistration(false);
					acc->unregistering = true;
				} catch (pj::Error& e)  {
					LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
				}
			} else {
				LOG(logINFO) << __FUNCTION__ << " register is not active";
			}
			int max_wait_ms = 2000;
			while (acc->unregistering && max_wait_ms >= 0) {
				pj_thread_sleep(10);
				max_wait_ms -= 10;
				// acc_inf = acc->getInfo();
			}
			if (acc->unregistering) {
				LOG(logERROR) << __FUNCTION__ << " error : unregister failed/timeout" << std::endl;
			}
			return;
		}
		LOG(logINFO) << __FUNCTION__ << "unregister: account not found (" << account_full_name << ")" << std::endl;
	}

	SecOpts sec;
	{
		string err;
		if (!parse_sec_opts(__FUNCTION__, config, transport, srtp, tls_ciphers, tls_version, srtp_crypto, sec, err)) {
			fail_action(config, type, label, username, username, err);
			return;
		}
	}

	Test *test = new Test(config, type);
	test->checks = checks;
	test->local_user = username;
	test->remote_user = username;
	test->label = label;
	test->expected_cause_code = expected_cause_code;
	test->from = username;
	test->type = type;
	test->srtp = srtp;
	// The REGISTER's own TLS connection is checked; no media, so
	// expected_srtp_crypto only applies to calls accepted on this account.
	test->expected_tls_version = expected_tls_version;
	test->expected_tls_cipher = expected_tls_cipher;

	LOG(logINFO) << __FUNCTION__ << " >> sip:" + account_full_name;

	AccountConfig acc_cfg;

	setTurnConfigAccount(acc_cfg, config, disable_turn);
	apply_ipv6_account_config(acc_cfg, config, registrar, transport);

	TransportId transport_id = select_transport_id(config, transport, registrar);
	if (transport_id == -1 && !transport.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": transport not supported for registrar: " << registrar;
		return;
	}
	if (transport_id != -1 && sec.tls_given()) {
		transport_id = select_sec_transport(config, transport_id, sec);
		if (transport_id == -1) {
			test->result_cause_code = 0;
			test->reason = "cannot create TLS transport for tls_ciphers/tls_version";
			test->update_result();
			return;
		}
	}
	if (transport_id != -1) {
		acc_cfg.sipConfig.transportId = transport_id;
	}

	if (reg_id != "" || instance_id != "") {
		LOG(logINFO) << __FUNCTION__ << " reg_id:" << reg_id << " instance_id:" << instance_id;
		if (transport_param == "udp") {
			LOG(logINFO) << __FUNCTION__ << " outbound rfc5626 not supported on transport UDP" << std::endl;
		} else {
			acc_cfg.natConfig.sipOutboundUse = true;
			if (reg_id != "")
				acc_cfg.natConfig.sipOutboundRegId = reg_id;
			if (instance_id != "")
				acc_cfg.natConfig.sipOutboundInstanceId = instance_id;
		}
	} else {
		acc_cfg.natConfig.sipOutboundUse = false;
	}
	for (auto x_hdr : x_headers) {
		acc_cfg.regConfig.headers.push_back(x_hdr);
	}

	if (transport_param == "tcp") {
		acc_cfg.idUri = "sip:" + account_aor + ";transport=tcp";
		acc_cfg.regConfig.registrarUri = "sip:" + registrar + ";transport=tcp";

		LOG(logINFO) << __FUNCTION__ << " SIP TCP idUri:<" << acc_cfg.idUri << "> registrarUri:<" << acc_cfg.regConfig.registrarUri << ">" << std::endl;

		if (!proxy.empty()) {
			acc_cfg.sipConfig.proxies.push_back("sip:" + proxy + ";transport=tcp");

			LOG(logINFO) << __FUNCTION__ << " SIP TCP proxies:<sip:" << proxy  << ";transport=tcp>" << std::endl;
		}
	} else if (transport_param == "tls") {
		if (transport_id == -1) {
			LOG(logERROR) << __FUNCTION__ << " TLS transport not supported";
			return;
		}
		acc_cfg.idUri = "sip:" + account_aor + ";transport=tls";
		acc_cfg.regConfig.registrarUri = "sip:" + registrar + ";transport=tls";

		LOG(logINFO) << __FUNCTION__ << " SIP TLS idUri:<" << acc_cfg.idUri << "> registrarUri:<" << acc_cfg.regConfig.registrarUri << ">" << std::endl;

		if (!proxy.empty()) {
			acc_cfg.sipConfig.proxies.push_back("sip:" + proxy + ";transport=tls");

			LOG(logINFO) << __FUNCTION__ << " SIP TLS proxies:<sip:" << proxy  << ";transport=tls>" << std::endl;
		}
	} else if (transport_param == "sips") {
		if (transport_id == -1) {
			LOG(logERROR) << __FUNCTION__ << " TLS transport not supported";

			return;
		}
		acc_cfg.idUri = "sips:" + account_aor;
		acc_cfg.regConfig.registrarUri = "sips:" + registrar;

		LOG(logINFO) << __FUNCTION__ << " SIPS idUri:<" << acc_cfg.idUri << "> registrarUri:<" << acc_cfg.regConfig.registrarUri << ">" << std::endl;

		if (!proxy.empty()) {
			acc_cfg.sipConfig.proxies.push_back("sips:" + proxy);

			LOG(logINFO) << __FUNCTION__ << " SIP TLS proxies:<sips:" << proxy << ">" << std::endl;
		}
	} else {
		acc_cfg.idUri = "sip:" + account_aor;
		acc_cfg.regConfig.registrarUri = "sip:" + registrar;

		LOG(logINFO) << __FUNCTION__ << " SIP UDP idUri:<" << acc_cfg.idUri << "> registrarUri:<" << acc_cfg.regConfig.registrarUri << ">" << std::endl;

		if (!proxy.empty()) {
			acc_cfg.sipConfig.proxies.push_back("sip:" + proxy);

			LOG(logINFO) << __FUNCTION__ << " SIP UDP proxies:<sip:" << proxy << ">" << std::endl;
		}
	}
	acc_cfg.sipConfig.authCreds.push_back(AuthCredInfo("digest", realm, auth_username, 0, password));
	acc_cfg.natConfig.contactRewriteUse = rewrite_contact;

	acc_cfg.sipConfig.contactUriParams = ";vr_acc=" + account_name;
	if (!contact_params.empty()) {
		acc_cfg.sipConfig.contactUriParams += ";" + contact_params;
	}

	// SRTP for incoming calls
	vr::tolower(srtp);
	if (srtp.find("dtls") != std::string::npos) {
		vr_log_available_dtls_ciphers(__FUNCTION__);
		acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;
		acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_DTLS_SRTP);

		LOG(logINFO) << __FUNCTION__ << " adding DTLS-SRTP capabilities";
	}
	if (srtp.find("sdes") != std::string::npos) {
		acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;
		acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_SDES);

		LOG(logINFO) << __FUNCTION__ << " adding SDES capabilities";
	}
	if (srtp.find("force") != std::string::npos) {
		acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_MANDATORY;

		LOG(logINFO) << __FUNCTION__ << " Forcing encryption";
	}
	apply_srtp_crypto(__FUNCTION__, acc_cfg, sec);

	// PRACK (100rel) support
	vr::tolower(prack_support);
	if (prack_support == "force") {
		LOG(logINFO) << __FUNCTION__ << " Forcing 100rel";

		acc_cfg.callConfig.prackUse = PJSUA_100REL_MANDATORY;
	}
	if (prack_support == "optional") {
		LOG(logINFO) << __FUNCTION__ << " 100rel is optional";

		acc_cfg.callConfig.prackUse = PJSUA_100REL_OPTIONAL;
	}

	if (!acc) {
		acc = config->createAccount(acc_cfg);
	} else {
		acc->modify(acc_cfg);
	}
	store_sec_opts(acc, sec);
	// Defaults for an accept on this account (it may override each one).
	acc->expected_tls_version = expected_tls_version;
	acc->expected_tls_cipher = expected_tls_cipher;
	acc->expected_srtp_crypto = expected_srtp_crypto;
	{
		// Incoming calls handled by the default spec see them as before
		// (an account created only by register accepts calls with them).
		std::lock_guard<std::mutex> lock(acc->spec_mutex);
		acc->default_spec.expected_tls_version = expected_tls_version;
		acc->default_spec.expected_tls_cipher = expected_tls_cipher;
		acc->default_spec.expected_srtp_crypto = expected_srtp_crypto;
	}
	acc->setTest(test);
	acc->account_name = account_name;
}

// Shared by do_call/do_accept: invalid REFER policy values fall back to
// defaults with a WARNING; reply/notify are ignored when process_transfers=true.
static void validate_refer_policy(const char *ctx, bool process_transfers, int &refer_reply_code, int &refer_notify_status) {
	if (refer_reply_code > 0 && (refer_reply_code < 200 || refer_reply_code > 699)) {
		LOG(logWARNING) << ctx << ": invalid refer_reply_code " << refer_reply_code
		                << " (expected <=0 or 200..699), falling back to 202";
		refer_reply_code = 202;
	}
	if (refer_notify_status != 0 && (refer_notify_status < 200 || refer_notify_status > 699)) {
		LOG(logWARNING) << ctx << ": invalid refer_notify_status " << refer_notify_status
		                << " (expected 0 or 200..699 - a final sipfrag status), falling back to 200";
		refer_notify_status = 200;
	}
	if (process_transfers && (refer_reply_code != 202 || refer_notify_status != 200)) {
		LOG(logWARNING) << ctx << ": refer_reply_code/refer_notify_status are ignored "
		                   "when process_transfers=true (pjsua follows the transfer)";
	}
}

void Action::do_accept(const vector<ActionParam> &params, const vector<ActionCheck> &checks, const pj::SipHeaderVector &x_headers) {
	string type {"accept"};
	string account_name {};
	string transport {};
	string label {};
	string play {play_silence};
	string recording {};
	bool record_early {false};
	string play_dtmf {};
	string expected_dtmf {};
	string timer {};
	string cancel_behavoir {};
	float min_mos {0.0};
	int max_duration {0};
	int ring_duration {0};
	int early_media {false};
	int hangup_duration {0};
	int expected_duration {0};
	int expected_setup_duration {0};
	DurationRange expected_duration_range;
	DurationRange expected_setup_duration_range;
	string expected_codec {""};
	int re_invite_interval {0};
	call_state_t wait_until {INV_STATE_NULL};
	bool rtp_stats {false};
	bool late_start {false};
	bool fail_on_accept {false};
	bool disable_turn {false};
	string srtp {"none"};
	string srtp_crypto {};
	string tls_ciphers {};
	string tls_version {};
	string expected_tls_version {};
	string expected_tls_cipher {};
	string expected_srtp_crypto {};
	string force_contact {};
	int code {200};
	int expected_cause_code {200};
	int call_count {-1};
	int response_delay {0};
	string reason {};
	string contact_params {};
	string prack_support {"none"};
	bool process_transfers {true};
	int refer_reply_code {202};
	int refer_notify_status {200};
	string match_from {};

	for (auto param : params) {
		if (param.name.compare("match_account") == 0) account_name = param.s_val;
		else if (param.name.compare("match_from") == 0) match_from = param.s_val;
		else if (param.name.compare("process_transfers") == 0) process_transfers = param.b_val;
		else if (param.name.compare("refer_reply_code") == 0) refer_reply_code = param.i_val;
		else if (param.name.compare("refer_notify_status") == 0) refer_notify_status = param.i_val;
		else if (param.name.compare("transport") == 0) transport = param.s_val;
		else if (param.name.compare("play") == 0 && param.s_val.length() > 0) play = param.s_val;
		else if (param.name.compare("record") == 0) recording = param.s_val;
		else if (param.name.compare("record_early") == 0) record_early = param.b_val;
		else if (param.name.compare("play_dtmf") == 0 && param.s_val.length() > 0) play_dtmf = param.s_val;
		else if (param.name.compare("expected_dtmf") == 0) expected_dtmf = param.s_val;
		else if (param.name.compare("timer") == 0 && param.s_val.length() > 0) timer = param.s_val;
		else if (param.name.compare("code") == 0) code = param.i_val;
		else if (param.name.compare("expected_cause_code") == 0) expected_cause_code = param.i_val;
		else if (param.name.compare("call_count") == 0) call_count = param.i_val;
		else if (param.name.compare("reason") == 0 && param.s_val.length() > 0) reason = param.s_val;
		else if (param.name.compare("label") == 0 && param.s_val.length() > 0) label = param.s_val;
		else if (param.name.compare("max_duration") == 0) max_duration = param.i_val;
		else if (param.name.compare("ring_duration") == 0) ring_duration = param.i_val;
		else if (param.name.compare("expected_duration") == 0) {
			if (param.type == APType::apt_integer) {
				expected_duration = param.i_val;
				expected_duration_range = DurationRange(param.i_val);
			} else if (param.type == APType::apt_string && param.s_val.length() > 0) {
				expected_duration_range = parseDurationRange(param.s_val);
				expected_duration = expected_duration_range.getSingleValue();
			}
		}
		else if (param.name.compare("expected_setup_duration") == 0) {
			if (param.type == APType::apt_integer) {
				expected_setup_duration = param.i_val;
				expected_setup_duration_range = DurationRange(param.i_val);
			} else if (param.type == APType::apt_string && param.s_val.length() > 0) {
				expected_setup_duration_range = parseDurationRange(param.s_val);
				expected_setup_duration = expected_setup_duration_range.getSingleValue();
			}
		}
		else if (param.name.compare("expected_codec") == 0) expected_codec = param.s_val;
		else if (param.name.compare("early_media") == 0) early_media = param.b_val;
		else if (param.name.compare("fail_on_accept") == 0) fail_on_accept = param.b_val;
		else if (param.name.compare("disable_turn") == 0) disable_turn = param.b_val;
		else if (param.name.compare("min_mos") == 0) min_mos = param.f_val;
		else if (param.name.compare("rtp_stats") == 0) rtp_stats = param.b_val;
		else if (param.name.compare("srtp") == 0 && param.s_val.length() > 0) srtp = param.s_val;
		else if (param.name.compare("srtp_crypto") == 0) srtp_crypto = param.s_val;
		else if (param.name.compare("tls_ciphers") == 0) tls_ciphers = param.s_val;
		else if (param.name.compare("tls_version") == 0) tls_version = param.s_val;
		else if (param.name.compare("expected_tls_version") == 0) expected_tls_version = param.s_val;
		else if (param.name.compare("expected_tls_cipher") == 0) expected_tls_cipher = param.s_val;
		else if (param.name.compare("expected_srtp_crypto") == 0) expected_srtp_crypto = param.s_val;
		else if (param.name.compare("force_contact") == 0) force_contact = param.s_val;
		else if (param.name.compare("late_start") == 0) late_start = param.b_val;
		else if (param.name.compare("wait_until") == 0) wait_until = get_call_state_from_string(param.s_val);
		else if (param.name.compare("hangup") == 0) hangup_duration = param.i_val;
		else if (param.name.compare("cancel") == 0) cancel_behavoir = param.s_val;
		else if (param.name.compare("re_invite_interval") == 0) re_invite_interval = param.i_val;
		else if (param.name.compare("response_delay") == 0) response_delay = param.i_val;
		else if (param.name.compare("contact_uri_params") == 0 && param.s_val.length() > 0) contact_params = param.s_val;
		else if (param.name.compare("require_100rel") == 0 && param.s_val.length() > 0) prack_support = param.s_val;
	}

	if (account_name.empty()) {
		LOG(logERROR) << __FUNCTION__ << " missing action parameters <match_account>" ;
		config->total_tasks_count += 100;

		return;
	}
	filter_accountname(&account_name);

	SecOpts sec;
	{
		string err;
		if (!parse_sec_opts(__FUNCTION__, config, transport, srtp, tls_ciphers, tls_version, srtp_crypto, sec, err)) {
			fail_action(config, type, label.empty() ? "accept_default" : label, "", account_name, err);
			return;
		}
	}

	// match_from: compiled once here, searched per incoming INVITE.
	std::regex match_from_re;
	if (!match_from.empty()) {
		try {
			match_from_re = std::regex(match_from);
		} catch (const std::regex_error &e) {
			fail_action(config, type, label.empty() ? "accept_default" : label, "", account_name,
			            "invalid match_from regex: " + match_from + " (" + e.what() + ")");
			return;
		}
	}

	// REFER policy: stored on the accept spec, copied onto each call's Test in
	// onIncomingCall(), resolved per-dialog in mod_voip_ranger.
	validate_refer_policy(__FUNCTION__, process_transfers, refer_reply_code, refer_notify_status);

	vr::tolower(transport);
	string transport_param = normalize_transport_param(transport);

	std::transform(expected_codec.begin(), expected_codec.end(), expected_codec.begin(), ::tolower);

	TestAccount *acc = config->findAccount(account_name);
	if (!acc || !force_contact.empty()) {
		AccountConfig acc_cfg;

		setTurnConfigAccount(acc_cfg, config, disable_turn);
		apply_ipv6_account_config(acc_cfg, config, account_name, transport);

		if (!force_contact.empty()){
			LOG(logINFO) << __FUNCTION__ << ":do_accept:force_contact:" << force_contact << "\n";
			acc_cfg.sipConfig.contactForced = force_contact;
		}

		TransportId transport_id = select_transport_id(config, transport, account_name);
		if (transport_id == -1 && !transport.empty()) {
			LOG(logERROR) << __FUNCTION__ << ": transport not supported for account: " << account_name;
			return;
		}
		if (transport_id != -1 && sec.tls_given()) {
			transport_id = select_sec_transport(config, transport_id, sec);
			if (transport_id == -1) {
				fail_action(config, type, label.empty() ? "accept_default" : label, "", account_name,
				            "cannot create TLS transport for tls_ciphers/tls_version");
				return;
			}
		}
		if (transport_id != -1) {
			acc_cfg.sipConfig.transportId = transport_id;
		}
		if (transport_param == "sips") {
			if (transport_id == -1) {
				LOG(logERROR) <<__FUNCTION__<<": TLS transport not supported.";
				return;
			}
			acc_cfg.idUri = "sips:" + account_name;
		} else {
			acc_cfg.idUri = "sip:" + account_name;
		}
		if (!timer.empty()) {
			if (timer.compare("inactive") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_INACTIVE;
			} else if (timer.compare("optionnal") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_OPTIONAL;
			} else if (timer.compare("required") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_REQUIRED;
			} else if (timer.compare("always") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_ALWAYS;
			}
			LOG(logINFO) << __FUNCTION__ << ":session timer["<<timer<<"]: "<< acc_cfg.callConfig.timerUse ;
		}

		if (!contact_params.empty()) {
			acc_cfg.sipConfig.contactUriParams = ";" + contact_params;
		}

		// SRTP
		vr::tolower(srtp);
		if (srtp.find("dtls") != std::string::npos) {
			vr_log_available_dtls_ciphers(__FUNCTION__);
			acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_DTLS_SRTP);
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;

			LOG(logINFO) << __FUNCTION__ << " adding DTLS-SRTP capabilities";
		}
		if (srtp.find("sdes") != std::string::npos) {
			acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_SDES);
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;

			LOG(logINFO) << __FUNCTION__ << " adding SDES capabilities";
		}
		if (srtp.find("force") != std::string::npos) {
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_MANDATORY;

			LOG(logINFO) << __FUNCTION__ << " Forcing encryption";
		}

		apply_srtp_crypto(__FUNCTION__, acc_cfg, sec);

		// PRACK (100rel) support
		vr::tolower(prack_support);
		if (prack_support == "force") {
			LOG(logINFO) << __FUNCTION__ << " Forcing 100rel";

			acc_cfg.callConfig.prackUse = PJSUA_100REL_MANDATORY;
		}
		if (prack_support == "optional") {
			LOG(logINFO) << __FUNCTION__ << " 100rel is optional";

			acc_cfg.callConfig.prackUse = PJSUA_100REL_OPTIONAL;
		}

		if (acc) {
			acc->modify(acc_cfg);
		} else {
			acc = config->createAccount(acc_cfg);
		}
		store_sec_opts(acc, sec);
	} else {
		// e.g. an account created by "register": its settings are kept
		warn_reused_account(__FUNCTION__, config, acc, sec);
	}

	if (fail_on_accept) {
		config->total_tasks_count -= 1;

		LOG(logINFO) << __FUNCTION__ << " decreasing task counter to " << config->total_tasks_count << " due to this accept should not happen";
	}

	// Total task count should be updated as well in a case of multiple calls
	if (call_count > 1) {
		config->total_tasks_count += call_count - 1;

		LOG(logINFO) << __FUNCTION__ << " Increasing task counter to " << config->total_tasks_count << " due to multiple calls";
	}

	if (expected_cause_code < 100 || expected_cause_code > 700) {
		expected_cause_code = 200;
	}

	if (code < 100 || code > 700) {
		code = 200;
	}

	AcceptSpec spec;
	spec.label = label;
	spec.checks = checks;
	spec.x_headers = x_headers;
	spec.call_count = call_count;
	spec.code = code;
	spec.reason = reason;
	spec.expected_cause_code = expected_cause_code;
	spec.hangup_duration = hangup_duration;
	spec.max_duration = max_duration;
	spec.ring_duration = ring_duration;
	spec.response_delay = response_delay;
	spec.re_invite_interval = re_invite_interval;
	spec.early_media = early_media;
	spec.late_start = late_start;
	spec.rtp_stats = rtp_stats;
	spec.min_mos = min_mos;
	spec.play = play;
	spec.play_dtmf = play_dtmf;
	spec.expected_dtmf = expected_dtmf;
	spec.recording = recording;
	spec.record_early = record_early;
	// Index per-call recording filenames when more than one call may be accepted
	// (call_count > 1, or -1 meaning unlimited). "auto" already yields a unique
	// per-call-id filename, so it needs no extra suffix. The running index
	// starts at 1 for this accept action.
	spec.index_recording = (call_count > 1 || call_count == -1) && recording.length() > 0 && recording != "auto";
	spec.accept_record_index = 0;
	spec.wait_state = wait_until;
	spec.cancel_behavoir = cancel_behavoir;
	spec.fail_on_accept = fail_on_accept;
	spec.process_transfers = process_transfers;
	spec.refer_reply_code = refer_reply_code;
	spec.refer_notify_status = refer_notify_status;
	spec.expected_duration = expected_duration;
	spec.expected_duration_range = expected_duration_range;
	spec.expected_setup_duration = expected_setup_duration;
	spec.expected_setup_duration_range = expected_setup_duration_range;
	spec.expected_codec = expected_codec;
	// Not given: keep the value set by register (or an earlier accept).
	if (!expected_tls_version.empty()) acc->expected_tls_version = expected_tls_version;
	if (!expected_tls_cipher.empty()) acc->expected_tls_cipher = expected_tls_cipher;
	if (!expected_srtp_crypto.empty()) acc->expected_srtp_crypto = expected_srtp_crypto;
	spec.expected_tls_version = acc->expected_tls_version;
	spec.expected_tls_cipher = acc->expected_tls_cipher;
	spec.expected_srtp_crypto = acc->expected_srtp_crypto;
	spec.match_from = match_from;
	spec.match_from_re = match_from_re;

	// Account-level settings (they configure the PJSIP account, or are shared
	// with accept_message).
	acc->accept_label = label;
	acc->timer = timer;
	acc->srtp = srtp;
	acc->force_contact = force_contact;
	acc->disable_turn = disable_turn;
	acc->account_name = account_name;

	// Store the spec: replace the default (no match_from) or the filtered spec
	// with the same regex string, else append a new filtered spec.
	std::lock_guard<std::mutex> lock(acc->spec_mutex);
	AcceptSpec *old = nullptr;
	if (match_from.empty()) {
		old = &acc->default_spec;
	} else {
		for (auto &s : acc->filtered_specs) {
			if (s.match_from == match_from) {
				old = &s;
				break;
			}
		}
	}
	if (old) {
		// The replaced spec's outstanding calls will never be attributed to it:
		// refund the tasks it still holds. A fail_on_accept spec holds none
		// (+1 in Config::process, -1 above); unlimited (-1) or exhausted (0)
		// specs hold none either.
		if (!old->fail_on_accept && old->call_count > 0) {
			config->total_tasks_count -= old->call_count;

			LOG(logINFO) << __FUNCTION__ << " decreasing task counter to " << config->total_tasks_count
			             << " due to accept[" << old->label << "] match_from[" << old->match_from
			             << "] replaced with " << old->call_count << " call(s) left";
		}
		*old = spec;
	} else {
		acc->filtered_specs.push_back(spec);
	}
	LOG(logINFO) << __FUNCTION__ << " accept spec label[" << label << "] match_from[" << match_from
	             << "] call_count[" << call_count << "] stored on account[" << account_name << "]";
}

void Action::do_call(const vector<ActionParam> &params, const vector<ActionCheck> &checks, const SipHeaderVector &x_headers) {
	string type {"call"};
	string play {play_silence};
	string play_dtmf {};
	string expected_dtmf {};
	string timer {};
	string caller {};
	string from {};
	string callee {};
	string to_uri {};
	string transport {"udp"};
	string username {};
	string auth_username {};
	string password {};
	string realm {"*"};
	string label {};
	string proxy {};
	string srtp {"none"};
	string srtp_crypto {};
	string tls_ciphers {};
	string tls_version {};
	string expected_tls_version {};
	string expected_tls_cipher {};
	string expected_srtp_crypto {};
	int expected_cause_code {200};
	call_state_t wait_until {INV_STATE_NULL};
	float min_mos {0.0};
	int max_duration {0};
	int max_ring_duration {60};
	int expected_duration {0};
	string expected_codec {""};
	int expected_setup_duration {0};
	DurationRange expected_duration_range;
	DurationRange expected_setup_duration_range;
	int hangup_duration {0};
	int early_cancel {0};
	int re_invite_interval {0};
	int call_count {1};
	int call_interval_ms {0};
	string recording {};
	bool record_early {false};
	bool rtp_stats {false};
	bool late_start {false};
	bool disable_turn {false};
	string force_contact {};
	string prack_support {"none"};
	bool process_transfers {true};
	int refer_reply_code {202};
	int refer_notify_status {200};

	for (auto param : params) {
		if (param.name.compare("callee") == 0) callee = param.s_val;
		else if (param.name.compare("caller") == 0) caller = param.s_val;
		else if (param.name.compare("process_transfers") == 0) process_transfers = param.b_val;
		else if (param.name.compare("refer_reply_code") == 0) refer_reply_code = param.i_val;
		else if (param.name.compare("refer_notify_status") == 0) refer_notify_status = param.i_val;
		else if (param.name.compare("from") == 0) from = param.s_val;
		else if (param.name.compare("to_uri") == 0) to_uri = param.s_val;
		else if (param.name.compare("transport") == 0) transport = param.s_val;
		else if (param.name.compare("play") == 0 && param.s_val.length() > 0) play = param.s_val;
		else if (param.name.compare("record") == 0) recording = param.s_val;
		else if (param.name.compare("record_early") == 0) record_early = param.b_val;
		else if (param.name.compare("play_dtmf") == 0 && param.s_val.length() > 0) play_dtmf = param.s_val;
		else if (param.name.compare("expected_dtmf") == 0) expected_dtmf = param.s_val;
		else if (param.name.compare("timer") == 0 && param.s_val.length() > 0) timer = param.s_val;
		else if (param.name.compare("username") == 0) username = param.s_val;
		else if (param.name.compare("auth_username") == 0) auth_username = param.s_val;
		else if (param.name.compare("password") == 0) password = param.s_val;
		else if (param.name.compare("realm") == 0 && param.s_val != "") realm = param.s_val;
		else if (param.name.compare("label") == 0) label = param.s_val;
		else if (param.name.compare("proxy") == 0) proxy = param.s_val;
		else if (param.name.compare("expected_cause_code") == 0) expected_cause_code = param.i_val;
		else if (param.name.compare("wait_until") == 0) wait_until = get_call_state_from_string(param.s_val);
		else if (param.name.compare("min_mos") == 0) min_mos = param.f_val;
		else if (param.name.compare("rtp_stats") == 0) rtp_stats = param.b_val;
		else if (param.name.compare("late_start") == 0) late_start = param.b_val;
		else if (param.name.compare("disable_turn") == 0) disable_turn = param.b_val;
		else if (param.name.compare("srtp") == 0 && param.s_val.length() > 0) srtp = param.s_val;
		else if (param.name.compare("srtp_crypto") == 0) srtp_crypto = param.s_val;
		else if (param.name.compare("tls_ciphers") == 0) tls_ciphers = param.s_val;
		else if (param.name.compare("tls_version") == 0) tls_version = param.s_val;
		else if (param.name.compare("expected_tls_version") == 0) expected_tls_version = param.s_val;
		else if (param.name.compare("expected_tls_cipher") == 0) expected_tls_cipher = param.s_val;
		else if (param.name.compare("expected_srtp_crypto") == 0) expected_srtp_crypto = param.s_val;
		else if (param.name.compare("force_contact") == 0) force_contact = param.s_val;
		else if (param.name.compare("max_duration") == 0) max_duration = param.i_val;
		else if (param.name.compare("max_ring_duration") == 0 && param.i_val != 0) max_ring_duration = param.i_val;
		else if (param.name.compare("expected_duration") == 0) {
			if (param.type == APType::apt_integer) {
				expected_duration = param.i_val;
				expected_duration_range = DurationRange(param.i_val);
			} else if (param.type == APType::apt_string && param.s_val.length() > 0) {
				expected_duration_range = parseDurationRange(param.s_val);
				expected_duration = expected_duration_range.getSingleValue();
			}
		}
		else if (param.name.compare("expected_codec") == 0) expected_codec = param.s_val;
		else if (param.name.compare("expected_setup_duration") == 0) {
			if (param.type == APType::apt_integer) {
				expected_setup_duration = param.i_val;
				expected_setup_duration_range = DurationRange(param.i_val);
			} else if (param.type == APType::apt_string && param.s_val.length() > 0) {
				expected_setup_duration_range = parseDurationRange(param.s_val);
				expected_setup_duration = expected_setup_duration_range.getSingleValue();
			}
		}
		else if (param.name.compare("hangup") == 0) hangup_duration = param.i_val;
		else if (param.name.compare("re_invite_interval") == 0) re_invite_interval = param.i_val;
		else if (param.name.compare("early_cancel") == 0) early_cancel = param.i_val;
		else if (param.name.compare("call_count") == 0) call_count = param.i_val;
		else if (param.name.compare("call_interval_ms") == 0) call_interval_ms = param.i_val;
		else if (param.name.compare("require_100rel") == 0 && param.s_val.length() > 0) prack_support = param.s_val;
	}

	if (caller.empty() || callee.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing action parameters <callee>/<caller>" ;

		config->total_tasks_count += 100;
		return;
	}

	SecOpts sec;
	{
		string err;
		if (!parse_sec_opts(__FUNCTION__, config, transport, srtp, tls_ciphers, tls_version, srtp_crypto, sec, err)) {
			fail_action(config, type, label, caller, callee, err);
			return;
		}
	}

	// REFER policy: stored per-Test below, resolved per-dialog in mod_voip_ranger.
	validate_refer_policy(__FUNCTION__, process_transfers, refer_reply_code, refer_notify_status);

	// Total task count should be updated as well in a case of multiple calls
	if (call_count > 1) {
		config->total_tasks_count += call_count - 1;

		LOG(logINFO) << __FUNCTION__ << " Increasing task counter to " << config->total_tasks_count << " due to multiple calls";
	}

	vr::tolower(transport);
	string transport_param = normalize_transport_param(transport);

	std::transform(expected_codec.begin(), expected_codec.end(), expected_codec.begin(), ::tolower);

	string account_uri {caller};
	if (transport_param != "udp") {
		account_uri = caller + ";transport=" + transport_param;
	}
	TestAccount* acc = config->findAccount(account_uri);
	if (!acc) {
		AccountConfig acc_cfg;

		setTurnConfigAccount(acc_cfg, config, disable_turn);

		string target_uri = to_uri.empty() ? callee : to_uri;
		apply_ipv6_account_config(acc_cfg, config, target_uri, transport);

		if (force_contact != "") {
			LOG(logINFO) << __FUNCTION__ << ":do_call:force_contact:" << force_contact << "\n";
			acc_cfg.sipConfig.contactForced = force_contact;
		}

		if (!timer.empty()) {
			if (timer.compare("inactive") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_INACTIVE;
			} else if (timer.compare("optionnal") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_OPTIONAL;
			} else if (timer.compare("required") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_REQUIRED;
			} else if (timer.compare("always") == 0) {
				acc_cfg.callConfig.timerUse = PJSUA_SIP_TIMER_ALWAYS;
			}
			LOG(logINFO) << __FUNCTION__ << ": session timer[" << timer << "] : " << acc_cfg.callConfig.timerUse ;
		}

		TransportId transport_id = select_transport_id(config, transport, target_uri);
		if (transport_id == -1 && !transport.empty()) {
			LOG(logERROR) << __FUNCTION__ << ": transport not supported for target: " << target_uri;
			return;
		}
		if (transport_id != -1 && sec.tls_given()) {
			transport_id = select_sec_transport(config, transport_id, sec);
			if (transport_id == -1) {
				fail_action(config, type, label, caller, callee, "cannot create TLS transport for tls_ciphers/tls_version");
				return;
			}
		}
		if (transport_id != -1) {
			acc_cfg.sipConfig.transportId = transport_id;
		}

		if (transport_param == "tcp") {
			acc_cfg.idUri = "sip:" + account_uri;

			LOG(logINFO) << __FUNCTION__ << " Account TCP idUri: <" << acc_cfg.idUri << ">" << std::endl;

			if (!proxy.empty()) {
				acc_cfg.sipConfig.proxies.push_back("sip:" + proxy + ";transport=tcp");

				LOG(logINFO) << __FUNCTION__ << " Account TCP proxies: <sip:" << proxy << ";transport=tcp>" << std::endl;
			}
		} else if (transport_param == "tls") {
			if (transport_id == -1) {
				LOG(logERROR) << __FUNCTION__ << ": TLS transport not supported" ;

				return;
			}
			acc_cfg.idUri = "sip:" + account_uri;

			LOG(logINFO) << __FUNCTION__ << " Account TLS idUri: <" << acc_cfg.idUri << ">" << std::endl;

			if (!proxy.empty()) {
				acc_cfg.sipConfig.proxies.push_back("sip:" + proxy + ";transport=tls");

				LOG(logINFO) << __FUNCTION__ << " Account TLS proxies: <sip:" << proxy << ";transport=tls>" << std::endl;
			}
		} else if (transport_param == "sips") {
			if (transport_id == -1) {
				LOG(logERROR) << __FUNCTION__ << ": sips(TLS) transport not supported" ;

				return;
			}
			acc_cfg.idUri = "sips:" + account_uri;

			LOG(logINFO) << __FUNCTION__ << " Account SIPS idUri: <" << acc_cfg.idUri << ">" << std::endl;

			if (!proxy.empty()) {
				acc_cfg.sipConfig.proxies.push_back("sips:" + proxy);

				LOG(logINFO) << __FUNCTION__ << " Account SIPS proxies: <sips:" << proxy << ">" << std::endl;
			}
		} else {
			acc_cfg.idUri = "sip:" + account_uri;

			LOG(logINFO) << __FUNCTION__ << " Account UDP idUri: <" << acc_cfg.idUri << ">" << std::endl;

			if (!proxy.empty()) {
				acc_cfg.sipConfig.proxies.push_back("sip:" + proxy);

				LOG(logINFO) << __FUNCTION__ << " Account UDP proxies: <sip:" << proxy << ">" << std::endl;
			}
		}

		if (!from.empty()) {
			if (!((from.find("sip:") != std::string::npos) || (from.find("sips:") != std::string::npos))) {
				if (transport == "sips") {
					from = "sips:" + from;
				} else {
					from = "sip:" + from;
				}
			}

			acc_cfg.idUri = from;

			LOG(logINFO) << __FUNCTION__ << " Account idUri: <" << acc_cfg.idUri << ">" << std::endl;
		}

		if (!username.empty() || !auth_username.empty()) {
			if (password.empty()) {
				LOG(logERROR) << __FUNCTION__ << ": realm specified missing password";

				return;
			}
			if (auth_username.empty()) {
				auth_username = username;
			}
			acc_cfg.sipConfig.authCreds.push_back(AuthCredInfo("digest", realm, auth_username, 0, password));
		}

		// SRTP
		vr::tolower(srtp);
		if (srtp.find("dtls") != std::string::npos) {
			vr_log_available_dtls_ciphers(__FUNCTION__);
			acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_DTLS_SRTP);
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;

			LOG(logINFO) << __FUNCTION__ << " adding DTLS-SRTP capabilities";
		}
		if (srtp.find("sdes") != std::string::npos) {
			acc_cfg.mediaConfig.srtpOpt.keyings.push_back(PJMEDIA_SRTP_KEYING_SDES);
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_OPTIONAL;

			LOG(logINFO) << __FUNCTION__ << " adding SDES capabilities";
		}
		if (srtp.find("force") != std::string::npos) {
			acc_cfg.mediaConfig.srtpUse = PJMEDIA_SRTP_MANDATORY;

			LOG(logINFO) << __FUNCTION__ << " Forcing encryption";
		}
		apply_srtp_crypto(__FUNCTION__, acc_cfg, sec);

		// PRACK (100rel) support
		vr::tolower(prack_support);
		if (prack_support == "force") {
			LOG(logINFO) << __FUNCTION__ << " Forcing 100rel";

			acc_cfg.callConfig.prackUse = PJSUA_100REL_MANDATORY;
		}
		if (prack_support == "optional") {
			LOG(logINFO) << __FUNCTION__ << " 100rel is optional";

			acc_cfg.callConfig.prackUse = PJSUA_100REL_OPTIONAL;
		}

		acc = config->createAccount(acc_cfg);
		store_sec_opts(acc, sec);

		LOG(logINFO) << __FUNCTION__ << ": session timer["<<timer<<"] :"<< acc_cfg.callConfig.timerUse << " TURN: "<< acc_cfg.natConfig.turnEnabled;
	} else {
		warn_reused_account(__FUNCTION__, config, acc, sec);
	}

	// When call_count > 1, each call gets a unique recording filename
	// ("<record>_<index>") so the calls do not overwrite each other. The index
	// is 1-based and becomes the base for any hold/unhold segment suffix.
	const bool index_recording = call_count > 1 && recording.length() > 0 && recording != "auto";
	int record_index = 0;

	do {
		record_index += 1;

		Test *test = new Test(config, type);
		memset(&test->sip_latency, 0, sizeof(sipLatency));
		test->wait_state = wait_until;

		if (test->wait_state != INV_STATE_NULL) {
			test->state = VPT_RUN_WAIT;
		}

		test->expected_duration = expected_duration;
		test->expected_duration_range = expected_duration_range;
		test->expected_setup_duration = expected_setup_duration;
		test->expected_setup_duration_range = expected_setup_duration_range;
		test->expected_codec = expected_codec;
		test->label = label;
		test->play = play;
		test->play_dtmf = play_dtmf;
		test->expected_dtmf = expected_dtmf;
		test->expected_tls_version = expected_tls_version;
		test->expected_tls_cipher = expected_tls_cipher;
		test->expected_srtp_crypto = expected_srtp_crypto;
		test->min_mos = min_mos;
		test->max_duration = max_duration;
		test->max_ring_duration = max_ring_duration;
		test->hangup_duration = hangup_duration;
		test->re_invite_interval = re_invite_interval;
		test->re_invite_next = re_invite_interval;
		test->recording = index_recording ? make_indexed_recording(recording, record_index) : recording;
		test->record_early = record_early;
		test->rtp_stats = rtp_stats;
		test->late_start = late_start;
		test->force_contact = force_contact;
		test->srtp = srtp;
		test->early_cancel = early_cancel;
		test->process_transfers = process_transfers;
		test->refer_reply_code = refer_reply_code;
		test->refer_notify_status = refer_notify_status;
		std::size_t pos = caller.find("@");

		if (pos!=std::string::npos) {
			test->local_user = caller.substr(0, pos);
		}

		pos = callee.find("@");

		if (pos!=std::string::npos) {
			test->remote_user = callee.substr(0, pos);
		}

		TestCall *call = new TestCall(acc);

		// vr_on_rx_request iterates config->calls on the PJSIP worker thread
		// under checking_calls; guard every mutation of the vector with it.
		config->checking_calls.lock();
		config->calls.push_back(call);
		config->checking_calls.unlock();

		call->test = test;
		test->checks = checks;
		test->expected_cause_code = expected_cause_code;
		test->from = caller;
		test->to = callee;
		test->type = type;
		acc->calls.push_back(call);
		CallOpParam prm(true);

		for (auto x_hdr : x_headers) {
			prm.txOption.headers.push_back(x_hdr);
		}

		prm.opt.audioCount = 1;
		prm.opt.videoCount = 0;

		LOG(logINFO) << "call->test:" << test << " " << call->test->type;
		LOG(logINFO) << "calling :" << callee;

		if (transport_param == "tls") {
			if (!to_uri.empty() && !safe_string_starts_with(to_uri, "sip")) {
				to_uri = "sip:" + to_uri + ";transport=tls";
			}
			try {
				call->makeCall("sip:" + callee + ";transport=tls", prm, to_uri);
			} catch (pj::Error& e)  {
				LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
			}
		} else if (transport_param == "sips") {
			if (!to_uri.empty() && !safe_string_starts_with(to_uri, "sips")) {
				to_uri = "sips:" + to_uri;
			}
			try {
				call->makeCall("sips:" + callee, prm, to_uri);
			} catch (pj::Error& e)  {
				LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
			}
		} else if (transport_param == "tcp") {
			if (!to_uri.empty() && !safe_string_starts_with(to_uri, "sip")) {
				to_uri = "sip:" + to_uri + ";transport=tcp";
			}
			try {
				call->makeCall("sip:" + callee + ";transport=tcp", prm, to_uri);
			} catch (pj::Error& e)  {
				LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
			}
		// Default UDP transport
		} else {
			if (!to_uri.empty() && !safe_string_starts_with(to_uri, "sip")) {
				to_uri = "sip:" + to_uri;
			}
			try {
				call->makeCall("sip:" + callee, prm, to_uri);
			} catch (pj::Error& e)  {
				LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
			}
		}

		pj_gettimeofday(&test->sip_latency.inviteSentTs);

		call_count -= 1;
		// Inter-call spacing to avoid flooding the remote peer when call_count > 1.
		// Unlike a blocking pj_thread_sleep(), do_wait() keeps servicing the
		// already-placed calls (DTMF, hangup timers, completion) on this thread
		// while the PJSUA worker threads handle SIP/media, so nothing stalls.
		// Skipped after the final iteration to avoid a tail delay.
		if (call_count >= 1 && call_interval_ms > 0) {
			vector<ActionParam> wait_params = get_params("wait");
			set_param_by_name(&wait_params, "ms", std::to_string(call_interval_ms).c_str());
			do_wait(wait_params);
		}
	} while (call_count >= 1);
}

void Action::do_turn(const vector<ActionParam> &params) {
	bool enabled {false};
	string server {};
	string username {};
	string password {};
	bool password_hashed {false};
	bool stun_only {false};
	bool sip_stun_use {false};
	bool media_stun_use {false};
	bool disable_ice {false};
	bool ice_trickle {false};

	for (auto param : params) {
		if (param.name.compare("enabled") == 0) enabled = param.b_val;
		else if (param.name.compare("server") == 0) server = param.s_val;
		else if (param.name.compare("username") == 0) username = param.s_val;
		else if (param.name.compare("password") == 0) password = param.s_val;
		else if (param.name.compare("password_hashed") == 0) password_hashed = param.b_val;
		else if (param.name.compare("sip_stun_use") == 0) sip_stun_use = param.b_val;
		else if (param.name.compare("media_stun_use") == 0) media_stun_use = param.b_val;
		else if (param.name.compare("stun_only") == 0) stun_only = param.b_val;
		else if (param.name.compare("disable_ice") == 0) disable_ice = param.b_val;
		else if (param.name.compare("ice_trickle") == 0) ice_trickle = param.b_val;
	}
	LOG(logINFO) << __FUNCTION__ << " enabled["<<enabled<<"] server["<<server<<"] username["<<username<<"] password["<<password<<"]:"<<password_hashed;

	config->turn_config.enabled = enabled;
	config->turn_config.server = server;
	config->turn_config.password_hashed = password_hashed;
	if (!username.empty())
		config->turn_config.username = username;
	if (!password.empty())
		config->turn_config.password = password;
	config->turn_config.media_stun_use = media_stun_use;
	config->turn_config.sip_stun_use = sip_stun_use;
	config->turn_config.stun_only = stun_only;
	config->turn_config.disable_ice = disable_ice;
	config->turn_config.ice_trickle = ice_trickle;
}


void Action::do_message(const vector<ActionParam> &params, const vector<ActionCheck> &checks, const SipHeaderVector &x_headers) {
	string to_uri {};
	string from {};
	string text {};
	string transport {"udp"};
	string username {};
	string password {};
	string realm {"*"};
	string label {};
	string tls_ciphers {};
	string tls_version {};
	int expected_cause_code {200};
	for (auto param : params) {
		if (param.name.compare("from") == 0) from = param.s_val;
		else if (param.name.compare("tls_ciphers") == 0) tls_ciphers = param.s_val;
		else if (param.name.compare("tls_version") == 0) tls_version = param.s_val;
		else if (param.name.compare("to_uri") == 0) to_uri = param.s_val;
		else if (param.name.compare("text") == 0) text = param.s_val;
		else if (param.name.compare("transport") == 0) transport = param.s_val;
		else if (param.name.compare("username") == 0) username = param.s_val;
		else if (param.name.compare("password") == 0) password = param.s_val;
		else if (param.name.compare("realm") == 0 && param.s_val != "") realm = param.s_val;
		else if (param.name.compare("label") == 0) label = param.s_val;
		else if (param.name.compare("expected_cause_code") == 0) expected_cause_code = param.i_val;
	}

	SecOpts sec;
	{
		string err;
		if (!parse_sec_opts(__FUNCTION__, config, transport, "", tls_ciphers, tls_version, "", sec, err)) {
			fail_action(config, "message", label, username, to_uri, err);
			return;
		}
	}

    string buddy_uri = "<sip:" + to_uri + ">";
    BuddyConfig bCfg;
    bCfg.uri = buddy_uri;
	bCfg.subscribe = false;

	TestAccount *acc = config->findAccount(from);

	string account_uri = from;
	string target_uri = to_uri;

	vr::tolower(transport);
	string transport_param = normalize_transport_param(transport);

	if (transport_param != "udp") {
		 account_uri = "sip:" + account_uri + ";transport=" + transport_param;
		 to_uri = to_uri + ";transport=" + transport_param;
	} else {
		 account_uri = "sip:" + account_uri;
	}
	if (!acc) { // account not found, creating one
		AccountConfig acc_cfg;

		apply_ipv6_account_config(acc_cfg, config, target_uri, transport);

		TransportId transport_id = select_transport_id(config, transport, target_uri);
		if (transport_id == -1 && !transport.empty()) {
			LOG(logERROR) << __FUNCTION__ << ": transport not supported for target: " << target_uri;
			return;
		}
		if (transport_id != -1 && sec.tls_given()) {
			transport_id = select_sec_transport(config, transport_id, sec);
			if (transport_id == -1) {
				fail_action(config, "message", label, username, target_uri, "cannot create TLS transport for tls_ciphers/tls_version");
				return;
			}
		}
		if (transport_id != -1) {
			acc_cfg.sipConfig.transportId = transport_id;
		}

		acc_cfg.idUri = account_uri;
		acc_cfg.sipConfig.authCreds.push_back(AuthCredInfo("digest", realm, username, 0, password));

		LOG(logINFO) <<__FUNCTION__ << ": create buddy account_uri:" << account_uri << "\n";

		acc = config->createAccount(acc_cfg);
		store_sec_opts(acc, sec);
	} else {
		warn_reused_account(__FUNCTION__, config, acc, sec);
	}

	Buddy buddy;
	Account& account = *acc;
    buddy.create(account, bCfg);
    // buddy.delete();
	string type{"message"};

	Test *test = new Test(config, type);
	test->checks = checks;
	test->local_user = username;
	test->remote_user = username;
	test->label = label;
	test->expected_cause_code = expected_cause_code;
	test->from = username;
	test->type = type;
	acc->test = test;

	SendInstantMessageParam param;
	param.content = text;
	param.txOption.targetUri = buddy_uri;

	for (auto x_hdr : x_headers) {
		param.txOption.headers.push_back(x_hdr);
	}

	LOG(logINFO) <<__FUNCTION__ << "sending... InstantMessage\n";

	buddy.sendInstantMessage(param);

	LOG(logINFO) <<__FUNCTION__ << ": sent InstantMessage\n";
}

void Action::do_accept_message(const vector<ActionParam> &params, const vector<ActionCheck> &checks, const pj::SipHeaderVector &x_headers) {
	string type {"accept_message"};
	string account_name {};
	string transport {};
	int code {200};
	int message_count {1};
	string label {};
	string reason {};
	string expected_message {};
	string tls_ciphers {};
	string tls_version {};
	for (auto param : params) {
		if (param.name.compare("account") == 0) account_name = param.s_val;
		else if (param.name.compare("tls_ciphers") == 0) tls_ciphers = param.s_val;
		else if (param.name.compare("tls_version") == 0) tls_version = param.s_val;
		else if (param.name.compare("transport") == 0) transport = param.s_val;
		else if (param.name.compare("code") == 0) code = param.i_val;
		else if (param.name.compare("message_count") == 0) message_count = param.i_val;
		else if (param.name.compare("reason") == 0 && param.s_val.length() > 0) reason = param.s_val;
		else if (param.name.compare("label") == 0) label = param.s_val;
		else if (param.name.compare("expected_message") == 0) expected_message = param.s_val;
	}

	if (account_name.empty()) {
		LOG(logERROR) <<__FUNCTION__<< " missing action parameters <account>";

		config->total_tasks_count += 100;
		return;
	}
	vr::tolower(transport);
	string transport_param = normalize_transport_param(transport);

	SecOpts sec;
	{
		string err;
		if (!parse_sec_opts(__FUNCTION__, config, transport, "", tls_ciphers, tls_version, "", sec, err)) {
			fail_action(config, type, label, "", account_name, err);
			return;
		}
	}

	TestAccount *acc = config->findAccount(account_name);
	AccountConfig acc_cfg;
	if (!acc) {

		apply_ipv6_account_config(acc_cfg, config, account_name, transport);
		TransportId transport_id = select_transport_id(config, transport, account_name);

		if (transport_id == -1 && !transport.empty()) {
			LOG(logERROR) << __FUNCTION__ << ": transport not supported for account: " << account_name;
			return;
		}
		if (transport_id != -1 && sec.tls_given()) {
			transport_id = select_sec_transport(config, transport_id, sec);
			if (transport_id == -1) {
				fail_action(config, type, label, "", account_name, "cannot create TLS transport for tls_ciphers/tls_version");
				return;
			}
		}
		if (transport_id != -1) {
			acc_cfg.sipConfig.transportId = transport_id;
		}
		if (transport_param == "sips") {
			if (transport_id == -1) {
				LOG(logERROR) << __FUNCTION__ << ": TLS transport not supported.";
				return;
			}
			acc_cfg.idUri = "sips:" + account_name;
		} else {
			acc_cfg.idUri = "sip:" + account_name;
		}

		if (acc) {
			acc->modify(acc_cfg);
		} else {
			acc = config->createAccount(acc_cfg);
		}
		store_sec_opts(acc, sec);
	} else {
		warn_reused_account(__FUNCTION__, config, acc, sec);
	}
	acc->accept_label = label;
	acc->reason = reason;
	acc->code = code;
	acc->message_count = message_count;
	acc->x_headers = x_headers;
	acc->checks = checks;

	Test *test = new Test(config, type);
	test->checks = checks;
	test->expected_cause_code = 200;
	acc->testAccept = test;
}

void Action::do_codec(const vector<ActionParam> &params) {
	string enable {};
	int priority {0};
	string disable {};
	for (auto param : params) {
		if (param.name.compare("enable") == 0) enable = param.s_val;
		else if (param.name.compare("priority") == 0) priority = param.i_val;
		else if (param.name.compare("disable") == 0) disable = param.s_val;
	}
	LOG(logINFO) << __FUNCTION__ << " enable[" << enable << "] with priority[" << priority << "] disable[" << disable << "]";
	if (!config->ep) {
		LOG(logERROR) << __FUNCTION__ << " PJSIP endpoint not available";
		return;
	}
	if (!disable.empty())
		config->ep->setCodecs(disable, 0);
	if (!enable.empty())
		config->ep->setCodecs(enable, priority);
}

void Action::do_bxfer(const vector<ActionParam> &params) {
	string caller {};
	string to_uri {};
	string label {"bxfer"};
	int expected_cause_code {200};

	for (auto &param : params) {
		if (param.name == "caller") caller = param.s_val;
		else if (param.name == "to_uri") to_uri = param.s_val;
		else if (param.name == "label") label = param.s_val;
		else if (param.name == "expected_cause_code") expected_cause_code = param.i_val;
	}

	// Trim surrounding whitespace before the empty guard so an all-whitespace
	// to_uri fails cleanly and the scheme check below can't be fooled.
	to_uri.erase(0, to_uri.find_first_not_of(" \t"));
	to_uri.erase(to_uri.find_last_not_of(" \t") + 1);

	// Create a test record immediately so any early failure can be reported via update_result()
	Test *test = new Test(config, "bxfer");
	test->label = label;
	test->local_user = caller;
	test->remote_user = to_uri;
	test->expected_cause_code = expected_cause_code;

	if (caller.empty() || to_uri.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing caller or to_uri";

		test->result_cause_code = 0;
		test->reason = "missing caller or to_uri";
		test->update_result();
		return;
	}

	// Normalise to_uri to name-addr form: add sip: scheme if omitted and wrap
	// in <> (required when the URI carries ?header=value parts, and always
	// valid for Refer-To). A value already wrapped in <> is passed verbatim -
	// it must then include the scheme itself.
	if (to_uri[0] != '<') {
		if (to_uri.find("sip:") != 0 && to_uri.find("sips:") != 0) {
			to_uri = "sip:" + to_uri;
		}
		to_uri = "<" + to_uri + ">";
	}

	TestAccount *caller_acc = find_caller_account(caller);
	if (!caller_acc) {
		LOG(logERROR) << __FUNCTION__ << ": account not found for caller: " << caller;

		test->result_cause_code = 0;
		test->reason = "caller account not found";
		test->update_result();
		return;
	}

	// Find a CONFIRMED call on that account to send the REFER on
	TestCall *target_call = nullptr;
	// Lock the call list
	config->checking_calls.lock();
	for (auto call : config->calls) {
		if (call->acc != caller_acc || !call->test) continue;
		try {
			CallInfo ci = call->getInfo();
			if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
				target_call = call;
				break;
			}
		} catch (pj::Error &e) {
			LOG(logERROR) << __FUNCTION__ << ": iteration over calls failed: " << e.reason;
		}
	}

	if (!target_call) {
		LOG(logERROR) << __FUNCTION__ << ": no CONFIRMED call on account: " << caller;

		config->checking_calls.unlock();
		test->result_cause_code = 0;
		test->reason = "no confirmed call found";
		test->update_result();
		return;
	}

	// Attach the test to the call so onCallTransferStatus() can report the results
	target_call->refer_test = test;
	try {
		CallOpParam prm;
		target_call->xfer(to_uri, prm);
		// refer_sent=true prevents do_wait from hanging up the call before the NOTIFY arrives
		target_call->refer_sent = true;

		LOG(logINFO) << __FUNCTION__ << ": REFER sent to " << to_uri << " from call " << target_call->getId();
	} catch (pj::Error &e) {
		// REFER could not be sent; detach test and report failure immediately
		LOG(logERROR) << __FUNCTION__ << ": xfer failed: " << e.reason;

		target_call->refer_test = nullptr;
		test->result_cause_code = 0;
		test->reason = "xfer() failed: " + e.reason;
		test->update_result();
	}
	config->checking_calls.unlock();
}

// Parses expected_notify_events="state1,min1-max1;state2,min2-max2;...".
// Malformed entries are logged and skipped individually rather than failing
// the whole scenario - a typo in one entry shouldn't silently disable the
// rest of the check.
static vector<ExpectedNotifyEvent> parse_expected_notify_events(const string &spec) {
	vector<ExpectedNotifyEvent> result;

	size_t start = 0;
	while (start <= spec.size()) {
		size_t semi = spec.find(';', start);
		string entry = spec.substr(start, semi == string::npos ? string::npos : semi - start);
		start = (semi == string::npos) ? spec.size() + 1 : semi + 1;

		// trim
		size_t b = entry.find_first_not_of(" \t");
		size_t e = entry.find_last_not_of(" \t");
		if (b == string::npos) continue; // blank entry (e.g. trailing ';')
		entry = entry.substr(b, e - b + 1);

		size_t comma = entry.find(',');
		size_t dash = entry.find('-', comma == string::npos ? 0 : comma + 1);
		if (comma == string::npos || dash == string::npos) {
			LOG(logERROR) << __FUNCTION__ << ": malformed expected_notify_events entry (want state,min-max): " << entry;
			continue;
		}

		ExpectedNotifyEvent ev;
		ev.state = entry.substr(0, comma);
		{
			size_t sb = ev.state.find_first_not_of(" \t");
			size_t se = ev.state.find_last_not_of(" \t");
			ev.state = (sb == string::npos) ? "" : ev.state.substr(sb, se - sb + 1);
		}
		string min_str = entry.substr(comma + 1, dash - comma - 1);
		string max_str = entry.substr(dash + 1);
		ev.min_ms = safe_atoi(min_str.c_str(), -1);
		ev.max_ms = safe_atoi(max_str.c_str(), -1);
		if (ev.state.empty() || ev.min_ms < 0 || ev.max_ms < 0 || ev.min_ms > ev.max_ms) {
			LOG(logERROR) << __FUNCTION__ << ": malformed expected_notify_events entry: " << entry;
			continue;
		}
		result.push_back(ev);
	}
	return result;
}

// SUBSCRIBE to a resource (presence/dialog/message-summary) from an existing
// account, subscriber-side only. Mirrors do_bxfer()'s shape: a Test is
// created up front and resolved asynchronously - by TestBuddy::onBuddyEvSubState()
// for presence/dialog, or TestAccount::onMwiInfo() for message-summary - once
// the subscription reaches Subscription-State: terminated (or the initial
// SUBSCRIBE is rejected outright). See README for the full state machine and
// the per-package caveats (expires is only adjustable for message-summary;
// presence/dialog auto-resubscribe on transient termination).
void Action::do_subscribe(const vector<ActionParam> &params, const vector<ActionCheck> &checks) {
	string caller {};
	string to_uri {};
	string event {"presence"};
	string label {"subscribe"};
	int expires {300};
	int expected_cause_code {200};
	string expected_notify_events_spec {};

	for (auto &param : params) {
		if (param.name == "caller") caller = param.s_val;
		else if (param.name == "to_uri") to_uri = param.s_val;
		else if (param.name == "event") event = param.s_val;
		else if (param.name == "label") label = param.s_val;
		else if (param.name == "expires") expires = param.i_val;
		else if (param.name == "expected_cause_code") expected_cause_code = param.i_val;
		else if (param.name == "expected_notify_events") expected_notify_events_spec = param.s_val;
	}

	// Create the test record immediately so any early failure can be reported via update_result()
	Test *test = new Test(config, "subscribe");
	test->label = label;
	test->checks = checks;
	test->expected_cause_code = expected_cause_code;
	test->local_user = caller;
	test->remote_user = to_uri;
	if (!expected_notify_events_spec.empty()) {
		test->expected_notify_events = parse_expected_notify_events(expected_notify_events_spec);
	}

	if (event != "presence" && event != "dialog" && event != "message-summary") {
		LOG(logERROR) << __FUNCTION__ << ": unsupported event package: " << event
		              << " (supported: presence, dialog, message-summary)";

		test->reason = "unsupported event package: " + event;
		test->update_result();
		return;
	}

	if (caller.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing caller";

		test->reason = "missing caller";
		test->update_result();
		return;
	}

	TestAccount *caller_acc = find_caller_account(caller);
	if (!caller_acc) {
		LOG(logERROR) << __FUNCTION__ << ": account not found for caller: " << caller;

		test->reason = "caller account not found";
		test->update_result();
		return;
	}

	if (event == "message-summary") {
		// MWI is account-scoped (RFC 3842): it subscribes to the account's own
		// AOR, there is no separate to_uri. expires is the one package where
		// pjsua2/pjsua actually exposes a configurable Expires.
		try {
			test->remote_user = caller_acc->getInfo().uri;
		} catch (pj::Error &) {
			// cosmetic only (JSON "to" field); ignore failures
		}
		if (!vr_set_mwi_enabled(caller_acc->getId(), true, (unsigned)(expires > 0 ? expires : 0))) {
			test->reason = "enabling MWI failed";
			test->update_result();
			return;
		}

		caller_acc->mwi_test = test;
		LOG(logINFO) << __FUNCTION__ << ": message-summary (MWI) subscription enabled for account " << caller;
		return; // async: TestAccount::onMwiInfo() resolves the test
	}

	// presence / dialog: dynamically created Buddy owning the subscription.
	if (to_uri.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing to_uri";

		test->reason = "missing to_uri";
		test->update_result();
		return;
	}
	if (expires != 300) {
		LOG(logWARNING) << __FUNCTION__ << ": expires is not adjustable for event=" << event
		                << " via pjsua2 (fixed at PJSUA_PRES_TIMER); ignoring";
	}

	string buddy_uri = to_uri;
	if (buddy_uri.find("sip:") != 0 && buddy_uri.find("sips:") != 0) {
		buddy_uri = "sip:" + buddy_uri;
	}

	BuddyConfig buddy_cfg;
	buddy_cfg.uri = buddy_uri;
	buddy_cfg.subscribe = false;
	buddy_cfg.subscribe_dlg_event = false;

	TestBuddy *buddy = new TestBuddy(caller_acc, test, event);
	try {
		buddy->create(*caller_acc, buddy_cfg);
		if (event == "presence") {
			buddy->subscribePresence(true);
		} else {
			buddy->subscribeDlgEvent(true);
		}
	} catch (pj::Error &e) {
		LOG(logERROR) << __FUNCTION__ << ": subscribe failed: " << e.reason;

		delete buddy;
		test->reason = "subscribe failed: " + e.reason;
		test->update_result();
		return;
	}

	config->subscriptions.push_back(buddy);
	LOG(logINFO) << __FUNCTION__ << ": SUBSCRIBE (" << event << ") sent to " << buddy_uri << " from " << caller;
}

// Wrapper for looking account in a "caller" form
TestAccount* Action::find_caller_account(const string &caller) {
	TestAccount *acc = config->findAccount(caller);
	if (acc) {
		return acc;
	}
	// Strip host part (user@host → user) and scheme prefix (sip:user → user)
	string user = caller;
	size_t at = user.find('@');
	if (at != string::npos) {
		user = user.substr(0, at);
	}
	size_t colon = user.rfind(':');
	if (colon != string::npos) {
		user = user.substr(colon + 1);
	}

	return config->findAccount(user);
}

void Action::do_hold(const vector<ActionParam> &params) {
	string caller {};
	for (auto &param : params) {
		if (param.name == "caller") caller = param.s_val;
	}
	if (caller.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing caller";

		return;
	}

	TestAccount *caller_acc = find_caller_account(caller);
	if (!caller_acc) {
		LOG(logERROR) << __FUNCTION__ << ": account not found for caller: " << caller;

		return;
	}

	config->checking_calls.lock();
	TestCall *target_call = nullptr;
	for (auto call : config->calls) {
		if (call->acc != caller_acc || !call->test) continue;
		try {
			CallInfo ci = call->getInfo();
			if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
				target_call = call;
				break;
			}
		} catch (pj::Error &e) {
			LOG(logERROR) << __FUNCTION__ << ": iteration over calls failed: " << e.reason;
		}
	}
	config->checking_calls.unlock();

	if (!target_call) {
		LOG(logERROR) << __FUNCTION__ << ": no CONFIRMED call on account: " << caller;

		return;
	}

	try {
		CallOpParam prm;
		target_call->setHold(prm);

		LOG(logINFO) << __FUNCTION__ << ": hold sent for call " << target_call->getId();
	} catch (pj::Error &e) {
		LOG(logERROR) << __FUNCTION__ << ": setHold failed: " << e.reason;
	}
}

void Action::do_unhold(const vector<ActionParam> &params) {
	string caller {};
	for (auto &param : params) {
		if (param.name == "caller") caller = param.s_val;
	}
	if (caller.empty()) {
		LOG(logERROR) << __FUNCTION__ << ": missing caller";

		return;
	}

	TestAccount *caller_acc = find_caller_account(caller);
	if (!caller_acc) {
		LOG(logERROR) << __FUNCTION__ << ": account not found for caller: " << caller;

		return;
	}

	config->checking_calls.lock();

	TestCall *target_call = nullptr;
	for (auto call : config->calls) {
		if (call->acc != caller_acc || !call->test) continue;
		try {
			CallInfo ci = call->getInfo();
			if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
				target_call = call;
				break;
			}
		} catch (pj::Error &e) {
			LOG(logERROR) << __FUNCTION__ << ": iteration over calls failed: " << e.reason;
		}
	}
	config->checking_calls.unlock();

	if (!target_call) {
		LOG(logERROR) << __FUNCTION__ << ": no CONFIRMED call on account: " << caller;

		return;
	}
	try {
		CallOpParam prm(true);
		prm.opt.audioCount = 1;
		prm.opt.videoCount = 0;
		prm.opt.flag |= PJSUA_CALL_UNHOLD;
		target_call->reinvite(prm);

		LOG(logINFO) << __FUNCTION__ << ": unhold sent for call " << target_call->getId();
	} catch (pj::Error &e) {
		LOG(logERROR) << __FUNCTION__ << ": reinvite (unhold) failed: " << e.reason;
	}
}

// Main polling loop that drives call and account test lifecycle.
void Action::do_wait(const vector<ActionParam> &params) {
	int duration_ms = 0;
	bool complete_all = false;

	for (auto param : params) {
		if (param.name.compare("ms") == 0) {
			duration_ms = param.i_val;
		}
		if (param.name.compare("complete") == 0) {
			complete_all = param.b_val;
		}
	}

	LOG(logINFO) << __FUNCTION__ << " processing duration_ms:" << duration_ms << " complete all tests:" << complete_all;

	bool completed = false;
	// Set when the wait exits because its deadline elapsed (as opposed to all
	// tests completing); used below to fail accepts with unfulfilled call_count.
	bool timed_out = false;
	const int initial_duration_ms = duration_ms;
	int tests_running = 0;
	// status_update gates one-shot log lines so they don't flood on every 10ms iteration
	bool status_update = true;

	while (!completed) {

		// Account-level tests (e.g. registration): clean up finished ones and count active ones.
		for (auto & account : config->accounts) {
			AccountInfo acc_inf = account->getInfo();

			if (account->test && account->test->state == VPT_DONE) {
				delete account->test;
				account->test = NULL;
			} else if (account->test) {
				tests_running += 1;
			}
			// accept/call_count, are considered "tests_running" when maximum duration is either not specified or reached.
			// One per accept spec (default and match_from) still expecting calls.
			if (duration_ms > 0 || duration_ms == -1) {
				std::lock_guard<std::mutex> lock(account->spec_mutex);
				if (account->default_spec.call_count > 0) {
					tests_running += 1;
				}
				for (auto &spec : account->filtered_specs) {
					if (spec.call_count > 0) {
						tests_running += 1;
					}
				}
			}
			// accept/message_count, are considered "tests_running" when maximum duration is either not specified or reached.
			if (account->message_count > 0 && (duration_ms > 0 || duration_ms == -1)) {
				tests_running += 1;
			}
			// event="message-summary" subscribe test pending (see TestAccount::onMwiInfo).
			if (account->mwi_test && account->mwi_test->state != VPT_DONE) {
				tests_running += 1;
			}
		}

		// event="presence"/"dialog" subscribe tests pending (see TestBuddy::onBuddyEvSubState).
		// Without this, wait complete="true" doesn't actually wait for a subscribe to
		// resolve - it only appeared to work when the SUBSCRIBE failed/resolved fast.
		for (auto &buddy : config->subscriptions) {
			if (buddy->test && buddy->test->state != VPT_DONE) {
				tests_running += 1;
			}
		}

		// Hold the mutex for the entire call-scan block so that PJSIP callbacks
		// (running on the network thread) cannot destroy calls while we inspect them.
		config->checking_calls.lock();

		// Incoming calls are accepted on the PJSIP network thread and queued in new_calls.
		// Move them into the main calls list here, on the wait-loop thread and under
		// checking_calls, to avoid touching config->calls from two threads simultaneously.
		config->new_calls_lock.lock();
		if (!config->new_calls.empty()) {
			auto it = config->new_calls.begin();
			config->calls.push_back(std::move(*it));
			config->new_calls.erase(it);
		}
		config->new_calls_lock.unlock();

		for (auto & call : config->calls) {
			if (call->test && call->test->state == VPT_DONE) {
				//CallInfo ci = call->getInfo();
				//if (ci.state == PJSIP_INV_STATE_DISCONNECTED)
				//LOG(logINFO) << "delete call test["<<call->test<<"] = " << config->removeCall(call);
				continue;
			} else if (call->test) {
				CallInfo ci = call->getInfo();
				if (status_update) {
					LOG(logDEBUG) << __FUNCTION__ << ": [call][" << call->getId() << "][test][" << (ci.role==0?"CALLER":"CALLEE") << "]["
						     << ci.callIdString << "][" << ci.remoteUri << "][" << ci.stateText << "|" << ci.state << "]duration["
						     << ci.connectDuration.sec << ">=" << call->test->hangup_duration<< "]";
				}

				// --- Pre-answer state: CALLING / EARLY / INCOMING ---
				// Drive the answer sequence: response_delay → ring_duration → final answer (or cancel).
				if (ci.state == PJSIP_INV_STATE_CALLING || ci.state == PJSIP_INV_STATE_EARLY || ci.state == PJSIP_INV_STATE_INCOMING)  {
					Test *test = call->test;
					if (test->response_delay > 0 && ci.totalDuration.sec >= test->response_delay && ci.state == PJSIP_INV_STATE_INCOMING) {
						CallOpParam prm;
						// Explicitly answer with 100
						CallOpParam prm_100;

						prm_100.statusCode = PJSIP_SC_TRYING;
						call->answer(prm_100);

						// If ring_duration is set, send 180/183 first; the final answer
						// will be sent on the next iteration once ring_duration elapses.
						if (test->ring_duration > 0) {

							prm.statusCode = PJSIP_SC_RINGING;
							if (test->early_media) {
								prm.statusCode = PJSIP_SC_PROGRESS;
							}

							call->answer(prm);
						} else {
							prm.reason = "OK";
							if (test->code) {
								prm.statusCode = test->code;
							} else {
								prm.statusCode = PJSIP_SC_OK;
							}
							call->answer(prm);
						}
						LOG(logINFO) << " Answering call[" << call->getId() << "] with " << prm.statusCode << " on call time: " << ci.totalDuration.sec;

					} else if (test->ring_duration > 0 && ci.totalDuration.sec >= (test->ring_duration + test->response_delay)) {
						// Ring duration elapsed — send the final answer now
						CallOpParam prm;
						prm.reason = "OK";

						if (test->code) {
							prm.statusCode = test->code;
						} else {
							prm.statusCode = PJSIP_SC_OK;
						}

						LOG(logINFO) << " Answering call[" << call->getId() << "] with " << test->code << " on call time: " << ci.totalDuration.sec;

						call->answer(prm);
					} else if (test->max_ring_duration && (test->max_ring_duration + test->response_delay) <= ci.totalDuration.sec) {
						// Caller gave up waiting — cancel the unanswered call
						LOG(logINFO) << __FUNCTION__ << "[cancelling:call][" << call->getId() << "][test][" << (ci.role==0?"CALLER":"CALLEE") << "]["
						     << ci.callIdString << "][" << ci.remoteUri << "][" << ci.stateText << "|" << ci.state << "]duration["
						     << ci.totalDuration.sec << ">=(" << test->max_ring_duration << " + " << test->response_delay << ")]";
						pj_gettimeofday(&test->sip_latency.byeSentTs);
						// Hangup is deferred via timer for the same reason as in the CONFIRMED branch:
						// calling it directly from this loop can race with PJSIP's dialog mutex.
						call->acc->config->ep->utilTimerSchedule(0, (Token)call);
					}

				// --- Connected state: CONFIRMED ---
				// Drive in-call features (re-INVITE, DTMF) and enforce hangup_duration.
				} else if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
					std::string res = "call[" + std::to_string(ci.lastStatusCode) + "] reason[" + ci.lastReason + "]";
					call->test->connect_duration = ci.connectDuration.sec;
					call->test->setup_duration = ci.totalDuration.sec - ci.connectDuration.sec;
					call->test->result_cause_code = (int)ci.lastStatusCode;
					call->test->reason = ci.lastReason;

					// Check re-invite: send a re-INVITE when re_invite_next seconds have elapsed
					if (call->test->re_invite_interval && ci.connectDuration.sec >= call->test->re_invite_next){
						if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
							CallOpParam prm(true);
							prm.opt.audioCount = 1;
							prm.opt.videoCount = 0;
							LOG(logINFO) << __FUNCTION__ << " re-invite : call in PJSIP_INV_STATE_CONFIRMED" ;
							try {
								call->reinvite(prm);
								call->test->re_invite_next = call->test->re_invite_next + call->test->re_invite_interval;
							} catch (pj::Error& e)  {
								if (e.status != 171140) {
									LOG(logERROR) << __FUNCTION__ << " error (" << e.status << "): [" << e.srcFile << "] " << e.reason << std::endl;
								}
							}
						}
					}

					// Check scheduled DTMF: send any digits whose delay_ms has been reached
					if (call->test->dtmf_seq_index < (int)call->test->dtmf_sequence.size()) {
						int connect_ms = ci.connectDuration.sec * 1000 + ci.connectDuration.msec;
						while (call->test->dtmf_seq_index < (int)call->test->dtmf_sequence.size()
						       && connect_ms >= call->test->dtmf_sequence[call->test->dtmf_seq_index].delay_ms) {
							try {
								call->dialDtmf(call->test->dtmf_sequence[call->test->dtmf_seq_index].digits);

								LOG(logINFO) << __FUNCTION__ << " [dtmf] Sending sequence: " << call->test->dtmf_sequence[call->test->dtmf_seq_index].digits;
							} catch (pj::Error& e) {
								LOG(logERROR) << __FUNCTION__ << " [dtmf] error (" << e.status << "): " << e.reason;
							}
							call->test->dtmf_seq_index += 1;
						}
					}

					// Check hangup: enforce hangup_duration once the call has been connected long enough
					if (call->test->hangup_duration && ci.connectDuration.sec >= call->test->hangup_duration){
						if (call->refer_sent) {
							// Keep the dialog alive while REFER is in progress.
							// Hangup is deferred to onCallTransferStatus(final=true).
							LOG(logDEBUG) << __FUNCTION__ << ": call[" << call->getId()
							              << "] hangup_duration reached while REFER is active, waiting for final transfer status";
						} else {
							if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
								LOG(logINFO) << "hangup : call in PJSIP_INV_STATE_CONFIRMED" ;
								pj_gettimeofday(&call->test->sip_latency.byeSentTs);
								// Defer hangup via timer: calling hangup() directly here can
								// deadlock if a PJSIP callback holds the dialog mutex concurrently.
								call->acc->config->ep->utilTimerSchedule(0, (Token)call);
							}
							call->test->update_result();
						}
					}
				}

				// Count this call as a running test if complete_all is set or the test
				// is explicitly waiting (VPT_RUN_WAIT) — both block loop exit.
				if (complete_all || call->test->state == VPT_RUN_WAIT) {
					tests_running += 1;
				}
			}
		}

		// Finalise any call tests that were waiting for async RTP statistics to arrive.
		// Tests remain in this list until rtp_stats_ready is set by the RTP thread.
		for (auto it = config->tests_with_rtp_stats.begin(); it != config->tests_with_rtp_stats.end();) {
			if ((*it)->rtp_stats_ready) {
				(*it)->update_result();

				LOG(logINFO) << __FUNCTION__ << " erase test at position:" << std::distance(config->tests_with_rtp_stats.begin(), it);

				it = config->tests_with_rtp_stats.erase(it);
			} else {
				tests_running += 1;
				++it;
 			}
		}
		// calls, can now be destroyed
		config->checking_calls.unlock();

		// Exit condition 1: all tracked tests finished (only relevant when complete_all=true)
		if (tests_running == 0 && complete_all) {
			LOG(logINFO) << __FUNCTION__ << LOG_COLOR_ERROR << ": action[wait] no more tests are running, exiting... " << LOG_COLOR_END;
			completed = true;
		}

		// Exit condition 2: timeout (duration_ms == -1 means no deadline)
		if (duration_ms <= 0 && duration_ms != -1) {
			LOG(logINFO) << __FUNCTION__ << LOG_COLOR_ERROR << ": action[wait] overall duration exceeded, exiting... " << LOG_COLOR_END;
			completed = true;
			timed_out = true;
		}

		if (tests_running > 0 && complete_all) {
			if (status_update) {
				LOG(logINFO) << __FUNCTION__ << LOG_COLOR_ERROR << ": action[wait] active account tests or call tests in run_wait[" << tests_running<< "] <<<<" << LOG_COLOR_END;
				status_update = false;
			}
			tests_running = 0;

			// Wait "long" (100ms) for tests to complete
			if (duration_ms > 0) {
				duration_ms -= 100;
			}

			pj_thread_sleep(100);
		} else {
			if (status_update) {
				LOG(logINFO) << __FUNCTION__ << LOG_COLOR_ERROR << ": action[wait] just wait for " << duration_ms <<  " ms" <<LOG_COLOR_END;
				status_update = false;
			}
			// Wait "short" (10ms) while counting down a plain "wait",
			// or spin indefinitely when duration_ms == -1 (no deadline set)
			if (duration_ms > 0) {
				duration_ms -= 10;
				pj_thread_sleep(10);
				continue;
			} else if (duration_ms == -1) {
				pj_thread_sleep(10);
				continue;
			}

			completed = true;
			LOG(logINFO) << __FUNCTION__ << ": completed";
		}
	}

	// A "complete" wait whose deadline expired while an accept action still
	// expects calls (call_count > 0) means those calls never arrived. Emit an
	// explicit FAIL result for each such accept and clear its pending count,
	// so a call arriving later is reported as unexpected (see onIncomingCall).
	// The timeout itself is not an error: accounts with fail_on_accept expect
	// no calls at all, so their pending count is not a failure.
	if (complete_all && timed_out && initial_duration_ms > 0) {
		// What a missing-calls FAIL needs from a spec; collected under
		// spec_mutex, reported after releasing it.
		struct MissingCalls {
			std::string label;
			int expected_cause_code;
			int call_count;
		};
		for (auto & account : config->accounts) {
			std::vector<MissingCalls> missing;
			{
				std::lock_guard<std::mutex> lock(account->spec_mutex);
				auto collect = [&missing](AcceptSpec &spec) {
					if (spec.call_count <= 0 || spec.fail_on_accept) {
						return;
					}
					MissingCalls m;
					m.label = spec.label;
					m.expected_cause_code = spec.expected_cause_code;
					m.call_count = spec.call_count;
					missing.push_back(m);
					spec.call_count = 0;
				};
				for (auto &spec : account->filtered_specs) {
					collect(spec);
				}
				collect(account->default_spec);
			}
			if (missing.empty()) {
				continue;
			}
			AccountInfo acc_inf = account->getInfo();
			for (auto &m : missing) {
				LOG(logINFO) << __FUNCTION__ << ": accept[" << m.label << "] still expects "
				             << m.call_count << " call(s) that never arrived, reporting FAIL";
				// The accept budgeted one task per expected call, but the whole
				// shortfall is reported as a single FAIL result: shrink the task
				// counter so every emitted result keeps a matching task.
				if (m.call_count > 1) {
					config->total_tasks_count -= m.call_count - 1;
					LOG(logINFO) << __FUNCTION__ << " decreasing task counter to " << config->total_tasks_count
					             << " due to expected calls that never arrived";
				}
				Test *test = new Test(config, "accept");
				test->label = m.label;
				test->expected_cause_code = m.expected_cause_code;
				// call_count > 0 makes update_result() report FAIL with "Still N calls left"
				test->call_count = m.call_count;
				test->local_user = acc_inf.uri;
				test->local_uri = acc_inf.uri;
				test->update_result();
				delete test;
			}
		}
	}
}
