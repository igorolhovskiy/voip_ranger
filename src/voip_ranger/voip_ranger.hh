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

#ifndef VOIP_RANGER_H
#define VOIP_RANGER_H
#include "action.hh"
#include <pjsua2.hpp>
#include <iostream>
#include <fstream>
#include <memory>
#include <vector>
#include <mutex>
#include <map>
#include <regex>
#include <pj/file_access.h>
#include "ezxml/ezxml.h"
#include <sstream>
#include <ctime>
#include <chrono>
#include "log.h"
#include "version.h"

#define LOG_COLOR_INFO "\e[1;35m"
#define LOG_COLOR_ERROR "\e[1;31m"
#define LOG_COLOR_END "\e[0m\n"

using namespace pj;

struct DurationRange {
	int min_val {0};
	int max_val {0};
	bool is_range {false};

	DurationRange();
	DurationRange(int single_val);
	DurationRange(int min_v, int max_v);

	bool isInRange(int value) const;
	int getSingleValue() const;
};

DurationRange parseDurationRange(const std::string& str);
bool validateDuration(const DurationRange& expected, int actual, std::string& error_msg, const std::string& param_name);

class TestAccount;
class TestCall;
class TestBuddy;
class Test;
class Config;

// RAII wrapper for PJSUA Player resources
class PjsuaPlayer {
private:
	pjsua_player_id player_id_;
	bool valid_;

public:
	PjsuaPlayer();
	~PjsuaPlayer();

	// Create player from file
	pj_status_t create(const pj_str_t* filename, unsigned options = 0);

	// Get player ID for PJSUA operations
	pjsua_player_id get_id() const;

	// Check if player is valid
	bool is_valid() const;

	// Get conference port
	pjsua_conf_port_id get_conf_port() const;

	// Manual destroy (optional, destructor will handle it)
	void destroy();

	// Non-copyable
	PjsuaPlayer(const PjsuaPlayer&) = delete;
	PjsuaPlayer& operator=(const PjsuaPlayer&) = delete;

	// Movable
	PjsuaPlayer(PjsuaPlayer&& other) noexcept;
	PjsuaPlayer& operator=(PjsuaPlayer&& other) noexcept;
};

// RAII wrapper for PJSUA Recorder resources  
class PjsuaRecorder {
private:
	pjsua_recorder_id recorder_id_;
	bool valid_;

public:
	PjsuaRecorder();
	~PjsuaRecorder();

	// Create recorder to file
	pj_status_t create(const pj_str_t* filename, unsigned enc_type = 0, 
					   void* enc_param = NULL, pj_ssize_t max_size = -1, 
					   unsigned options = 0);

	// Get recorder ID for PJSUA operations
	pjsua_recorder_id get_id() const;

	// Check if recorder is valid
	bool is_valid() const;

	// Get conference port
	pjsua_conf_port_id get_conf_port() const;

	// Manual destroy (optional, destructor will handle it)
	void destroy();

	// Non-copyable
	PjsuaRecorder(const PjsuaRecorder&) = delete;
	PjsuaRecorder& operator=(const PjsuaRecorder&) = delete;

	// Movable
	PjsuaRecorder(PjsuaRecorder&& other) noexcept;
	PjsuaRecorder& operator=(PjsuaRecorder&& other) noexcept;
};

struct sipLatency {
	int invite100Ms;
	int invite18xMs;
	int invite200Ms;
	int bye200Ms;
	pj_time_val inviteSentTs;
	pj_time_val byeSentTs;
};

// One NOTIFY observed for a "subscribe" action, in order of arrival.
// t_ms is relative to the SUBSCRIBE being confirmed (first 2xx response).
struct NotifyEvent {
	int t_ms {0};
	std::string state;
	std::string reason;
};

// One entry of a "subscribe" action's expected_notify_events parameter:
// "state,min-max" - state must occur (case-insensitively) at a t_ms within
// [min_ms, max_ms]. Parsed by Action::do_subscribe(), checked in
// Test::update_result() against notify_events
struct ExpectedNotifyEvent {
	std::string state;
	int min_ms {0};
	int max_ms {0};
};

class ResultFile {
	public:
		ResultFile(const std::string& file_name);
		void flush();
		bool open();
		void close();
		bool write(const std::string& res);
		std::string name;
	private:
		std::fstream file;
};

class VoipRangerEndpoint : public Endpoint {
	public:
		Config *config;
		void setCodecs(string &list, int priority);
		// Override for PJSUA endpoint for correct hangups
		virtual void onTimer(const OnTimerParam &prm) override;
		// Records the negotiated TLS version/cipher of each SIP TLS connection
		// (keyed by pjsip_transport*) so results can report them.
		virtual void onTransportState(const OnTransportStateParam &prm) override;
		bool getTlsInfo(void *transport, std::string &version, std::string &cipher);
	private:
		void onSelectAccount(OnSelectAccountParam &param);
		std::mutex tls_info_lock;
		std::map<void *, std::pair<std::string, std::string>> tls_info;
};

typedef struct turn_config {
	bool enabled;
	bool stun_only;
	bool sip_stun_use;
	bool media_stun_use;
	std::string server;
	std::string username;
	std::string password;
	bool password_hashed;
	bool disable_ice;
	bool ice_trickle;
} turn_config_t;

class Config {
	public:
		Config(const std::string& result_file_name);
		~Config();
		void log(const std::string& message);
		bool process(const std::string& ConfigFileName, const std::string& jsonResultFile);
		bool wait(bool complete_all);
		TestAccount* findAccount(std::string);
		TestAccount* createAccount(AccountConfig acc_cfg);
		void createDefaultAccount();
		turn_config_t turn_config;
		std::vector<TestAccount *> accounts;
		std::vector<TestCall *> calls;
		std::vector<TestCall *> new_calls;
		std::vector<TestBuddy *> subscriptions;
		std::vector<Test *> tests;
		std::vector<std::string> testResults;
		ezxml_t xml_conf_head;
		ezxml_t xml_test;
		void set_output_file(const std::string&);
		bool removeCall(TestCall *call);
		bool graceful_shutdown;
		bool rewrite_ack_transport;
		TransportId transport_id_udp{-1};
		TransportId transport_id_tcp{-1};
		TransportId transport_id_tls{-1};
		TransportId transport_id_udp6{-1};
		TransportId transport_id_tcp6{-1};
		TransportId transport_id_tls6{-1};
		int total_tasks_count;
		int json_result_count;
		int failed_tests_count;
		Action action;
		ResultFile result_file;
		std::mutex checking_calls;
		std::mutex new_calls_lock;
		struct {
			string ca_list;
			string private_key;
			string certificate;
			int verify_server;
			int verify_client;
			// --tls-ciphers / --tls-version; empty / 0 = not set (PJSIP defaults)
			std::vector<int> ciphers;
			unsigned proto {0};
		} tls_cfg;
		// TLS settings that the default TLS/TLS6 transports were created with
		// (proto is the effective bitmask, never 0).
		unsigned tls_default_proto() const;
		// Transport templates for extra per-action TLS listeners (port 0).
		TransportConfig tls_tcfg4;
		TransportConfig tls_tcfg6;
		// Returns the TLS transport for (ciphers, proto, v6): the default one when
		// the pair equals the default settings, otherwise a cached or newly
		// created extra listener. -1 on failure.
		TransportId getTlsTransport(const std::vector<int> &ciphers, unsigned proto, bool v6);
		std::mutex tls_transports_lock;
		std::map<std::string, TransportId> tls_transports;
		struct {
			string public_address{};
			string bound_address{};
		} ip_cfg;
		struct {
			int port;
			int port_range;
		} rtp_cfg;
		std::vector<Test *> tests_with_rtp_stats;
		VoipRangerEndpoint *ep;
		std::mutex process_result;
	private:
		std::string configFileName;
};

typedef enum call_wait_state {
	INV_STATE_NULL,        //0 Before INVITE is sent or received
	INV_STATE_CALLING,     //1 After INVITE is sent
	INV_STATE_INCOMING,    //2 After INVITE is received.
	INV_STATE_EARLY,       //3 After response with To tag.
	INV_STATE_CONNECTING,  //4 After 2xx is sent/received.
	INV_STATE_CONFIRMED,   //5 After ACK is sent/received.
	INV_STATE_DISCONNECTED
} call_state_t;

call_state_t get_call_state_from_string (string state);
string get_call_state_string (call_state_t state);

// Insert "_<index>" into a recording filename, before the file extension
// (e.g. "rec.wav" + 2 -> "rec_2.wav"; "rec" + 2 -> "rec_2"). Used to make
// per-call recording filenames unique when call_count > 1 and as the base for
// the hold/unhold "_<n>" segment suffix, so the two mechanisms never collide.
string make_indexed_recording (const string &base, int index);

// Default value of the "play" parameter: no player is created, so silence is sent.
const char play_silence[] = "silence";

typedef enum test_run_state {
	VPT_RUN,              // test is running
	VPT_RUN_WAIT,         // test is running and will block execution when command wait is used
	VPT_DONE              // test is completed
} test_state_t;

class Test {
	public:
		Test(Config *config, const string& type);
		std::string type;
		void update_result(void);
		std::string from{""};
		std::string to{""};
		int expected_cause_code{-1};
		pjsip_status_code code;
		int result_cause_code{-1};
		bool completed {false};
		std::string start_time;
		std::string end_time;
		float min_mos{0.0};
		float mos{0.0};        // Listening Quality (LQ), worst direction, lowest across streams
		float mos_cq{0.0};     // Conversational Quality (LQ minus delay impairment)
		bool rtp_stats {false};
		bool late_start {false};
		std::string force_contact {""};
		std::string reason {""};
		int connect_duration {0};
		int hangup_duration {0};
		int re_invite_next {0};
		int re_invite_interval {0};
		int setup_duration {0};
		int expected_setup_duration {0};
		DurationRange expected_setup_duration_range;
		std::string codec {};
		std::string expected_codec {};
		int expected_duration {0};
		DurationRange expected_duration_range;
		int max_duration {0};
		int ring_duration {0};
		int response_delay {0};
		int early_cancel {0};
		bool early_media {false};
		int rtp_stats_count {0};
		int max_ring_duration {0};
		std::string local_user;
		std::string local_uri;
		std::string local_contact;
		std::string remote_user;
		std::string remote_uri;
		std::string remote_contact;
		std::string call_direction;
		std::string sip_call_id {""};
		// Incoming REFER policy (see mod_voip_ranger.cc); reply/notify values
		// apply only when process_transfers is false.
		bool process_transfers {true};
		int refer_reply_code {202};
		int refer_notify_status {200};
		std::string label {"default"};
		std::string accept_label {"accept_default"};
		std::string transport;
		std::string peer_socket;
		std::string dtmf_recv;
		std::string expected_dtmf {};
		std::string cancel_behavoir {""};
		call_state_t wait_state {INV_STATE_NULL};
		test_state_t state {VPT_RUN};
		int call_id {0};
		std::string recording {""};
		bool record_early {false};
		bool is_recording_running {false};
		std::string record_fn;
		std::string reference_fn;
		std::string rtp_stats_json;
		std::string play;
		std::string play_dtmf;
		struct DtmfSequenceItem {
			int delay_ms;
			std::string digits;
		};
		std::vector<DtmfSequenceItem> dtmf_sequence;
		int dtmf_seq_index {0};
		std::string srtp;
		// Negotiated security parameters, reported only when known.
		std::string tls_version;
		std::string tls_cipher;
		std::string srtp_crypto;
		// Expected values (case-insensitive string match); empty = not checked.
		std::string expected_tls_version;
		std::string expected_tls_cipher;
		std::string expected_srtp_crypto;
		void *sip_transport {nullptr};
		int call_count {-1};
		bool rtp_stats_ready{false};
		bool queued {false};
		bool fail_on_accept {false};
		bool unexpected_call {false};
		std::string expected_message;
		std::string message;
		vector<ActionCheck> checks;
		Config *config;
		sipLatency sip_latency;
		std::vector<NotifyEvent> notify_events;
		bool subscribe_confirmed {false};
		std::chrono::steady_clock::time_point subscribe_confirmed_tp;
		std::vector<ExpectedNotifyEvent> expected_notify_events;
};

// Per-call settings of one "accept" action. An account holds one default spec
// (accept without match_from; the last such accept wins) and any number of
// filtered specs (accept with match_from, one per distinct regex string).
// onIncomingCall() selects one spec per INVITE and builds the call's Test from it.
struct AcceptSpec {
	std::string label {"default"};
	vector<ActionCheck> checks;
	SipHeaderVector x_headers;
	int call_count {-1};
	int code {200};
	std::string reason;
	int expected_cause_code {200};
	int hangup_duration {0};
	int max_duration {0};
	int ring_duration {0};
	int response_delay {0};
	int re_invite_interval {0};
	bool early_media {false};
	bool late_start {false};
	bool rtp_stats {false};
	float min_mos {0.0};
	std::string play;
	std::string play_dtmf;
	std::string expected_dtmf;
	std::string recording;
	bool record_early {false};
	// When set, each accepted call's recording filename gets a unique
	// "_<accept_record_index>" suffix so concurrent/sequential calls on this
	// spec never overwrite each other. Decided once in do_accept from the
	// configured call_count; the running index counts accepted calls (1-based).
	bool index_recording {false};
	int accept_record_index {0};
	call_state_t wait_state {INV_STATE_NULL};
	std::string cancel_behavoir;
	bool fail_on_accept {false};
	// Incoming REFER policy; copied onto each call's Test in onIncomingCall().
	bool process_transfers {true};
	int refer_reply_code {202};
	int refer_notify_status {200};
	int expected_duration {0};
	DurationRange expected_duration_range;
	int expected_setup_duration {0};
	DurationRange expected_setup_duration_range;
	std::string expected_codec;
	// Copied onto each accepted call's Test (see Test::expected_tls_version).
	std::string expected_tls_version;
	std::string expected_tls_cipher;
	std::string expected_srtp_crypto;
	// Empty for the default spec. Otherwise a regex searched in the printed
	// From header of the incoming INVITE (compiled once in do_accept).
	std::string match_from;
	std::regex match_from_re;
};

class TestAccount : public Account {
	public:
		std::vector<TestCall *> calls;
		Test *test;
		Test *testAccept;
		Config *config;
		void setTest(Test *test);
		TestAccount();
		~TestAccount();
		void removeCall(Call *call);
		virtual void onRegState(OnRegStateParam &prm);
		virtual void onIncomingCall(OnIncomingCallParam &iprm);
		virtual void onInstantMessage(OnInstantMessageParam &prm);
		virtual void onInstantMessageStatus(OnInstantMessageStatusParam &prm);
		virtual void onMwiInfo(OnMwiInfoParam &prm) override;
		// Accept specs (see AcceptSpec). Guarded by spec_mutex: do_accept and
		// do_wait run on the main thread, onIncomingCall on the PJSIP thread.
		// Never keep an AcceptSpec* after releasing the mutex, and never call
		// into PJSIP from the main thread while holding it.
		AcceptSpec default_spec;
		std::vector<AcceptSpec> filtered_specs;
		std::mutex spec_mutex;
		// Caller must hold spec_mutex. Returns the spec for an INVITE whose
		// printed From header is from_hdr. Candidates are the filtered specs whose
		// regex matches, in declaration order, then the default spec. The first
		// candidate with call_count != 0 (or fail_on_accept) wins; if all are exhausted, the first
		// candidate (so the extra call is reported against it as unexpected).
		AcceptSpec *select_spec(const std::string &from_hdr);
		Test *mwi_test {nullptr};
		bool unregistering {false};
		std::string force_contact;
		bool disable_turn {false};
		int message_count {-1};
		// Account-level play file (set in Config::createAccount); default_spec.play
		// is seeded from it.
		std::string play;
		std::string timer;
		std::string srtp;
		// Resolved TLS / SRTP crypto settings the account was configured with
		// (sec_opts_set is false for accounts created without them, which then
		// use the command-line/default values).
		bool sec_opts_set {false};
		std::vector<int> tls_ciphers;
		unsigned tls_proto {0};
		std::vector<std::string> srtp_crypto;
		// Set by register (and by accept when given); each accept seeds its spec
		// from these, so "not given" keeps the value from register/earlier accept.
		std::string expected_tls_version;
		std::string expected_tls_cipher;
		std::string expected_srtp_crypto;
		std::string account_name {""};
		// accept_label/code/reason/x_headers/checks are also written by
		// accept_message and read by its handler. Incoming calls use the spec.
		std::string accept_label;
		std::string reason;
		int code {200};
		SipHeaderVector x_headers;
		vector<ActionCheck> checks;
};

class TestCall : public Call {
	public:
		TestCall(TestAccount *acc, int call_id=PJSUA_INVALID_ID);
		~TestCall();
		Test *test;
		void setTest(Test *test);
		virtual void onCallRxOffer(OnCallTsxStateParam &prm);
		virtual void onCallTsxState(OnCallTsxStateParam &prm);
		virtual void onCallState(OnCallStateParam &prm);
		virtual void onCallTransferStatus(OnCallTransferStatusParam &prm) override;
		virtual void onStreamCreated(OnStreamCreatedParam &prm);
		virtual void onCallMediaState(OnCallMediaStateParam &prm);
		virtual void onCallMediaUpdate(OnCallMediaStateParam &prm);
		virtual void onStreamDestroyed(OnStreamDestroyedParam &prm);
		virtual void onDtmfDigit(OnDtmfDigitParam &prm);
		void makeCall(const string &dst_uri, const CallOpParam &prm, const string &to_uri);
		void hangup(const CallOpParam &prm);

		// RAII-managed resources for automatic cleanup
		PjsuaRecorder recorder;
		PjsuaPlayer player;

		int role;
		int rtt;
		bool hold_state {false};
		int unhold_count {1};
		bool refer_sent {false};
		Test *refer_test {nullptr};
		bool is_disconnecting(){return disconnecting;};
		TestAccount *acc;
	private:
		bool disconnecting;
};

// "subscribe" action (event="presence"|"dialog"): a dynamically created Buddy
// owning one subscription.
class TestBuddy : public Buddy {
	public:
		TestBuddy(TestAccount *acc, Test *test, const std::string &event_package);
		~TestBuddy();
		virtual void onBuddyEvSubState(OnBuddyEvSubStateParam &prm) override;
		virtual void onBuddyEvSubDlgEventState(OnBuddyEvSubStateParam &prm) override;
		TestAccount *acc;
		Test *test;
		std::string event_package;
};

bool stob(std::string s);

// mod_voip_ranger behaviour toggles (defined in mod_voip_ranger.cc).
void vr_set_rewrite_ack(bool enabled);
void vr_set_config(Config *cfg);
void vr_clear_refer_seen(const std::string &call_id);

// Raw pjsua-level MWI enable/disable (pjsua2's Account::modify() would reset
// other account fields to AccountConfig defaults, so this fetches-and-patches
// the live pjsua config directly instead). expires_if_enabling is ignored
// when enabled=false. Returns false on failure (logged).
bool vr_set_mwi_enabled(int acc_id, bool enabled, unsigned expires_if_enabling);

#endif
