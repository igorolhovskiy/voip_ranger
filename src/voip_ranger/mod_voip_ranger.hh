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

#ifndef MOD_VOIP_RANGER_H
#define MOD_VOIP_RANGER_H

// #include "mod_voip_ranger.h"
#include "voip_ranger.hh"

pj_status_t vr_on_tx_msg(pjsip_tx_data *tdata);
pj_bool_t vr_on_rx_request(pjsip_rx_data *rdata);
pj_bool_t vr_on_rx_msg_log(pjsip_rx_data *rdata);
pj_status_t vr_on_tx_msg_log(pjsip_tx_data *tdata);

const char *mod_name = "mod_voip_ranger";

pjsip_module mod_voip_ranger = {
	NULL, NULL,                     /* prev, next.              */
	{ (char *)mod_name, 15 },      /* Name.                    */
	-1,                             /* Id                       */
	//PJSIP_MOD_PRIORITY_APPLICATION, /* Priority                 */
	1,
	NULL,                           /* load()                   */
	NULL,                           /* start()                  */
	NULL,                           /* stop()                   */
	NULL,                           /* unload()                 */
	vr_on_rx_request,               /* on_rx_request()          */
	NULL,                           /* on_rx_response()         */
	vr_on_tx_msg,                   /* on_tx_request()          */
	NULL,                           /* on_tx_response()         */
	NULL,                           /* on_tsx_state()           */
};

// SIP message trace at logDEBUG. Priority 0 (below mod_voip_ranger's 1) so RX
// is logged before any module can consume it and TX after all rewrites.
const char *mod_msg_logger_name = "mod_vr_msg_logger";

pjsip_module mod_vr_msg_logger = {
	NULL, NULL,                     /* prev, next.              */
	{ (char *)mod_msg_logger_name, 17 }, /* Name.               */
	-1,                             /* Id                       */
	0,                              /* Priority                 */
	NULL,                           /* load()                   */
	NULL,                           /* start()                  */
	NULL,                           /* stop()                   */
	NULL,                           /* unload()                 */
	vr_on_rx_msg_log,               /* on_rx_request()          */
	vr_on_rx_msg_log,               /* on_rx_response()         */
	vr_on_tx_msg_log,               /* on_tx_request()          */
	vr_on_tx_msg_log,               /* on_tx_response()         */
	NULL,                           /* on_tsx_state()           */
};

#endif
