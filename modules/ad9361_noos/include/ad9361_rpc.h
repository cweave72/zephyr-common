/*******************************************************************************
 *  @file: ad9361_rpc.h
 *
 *  @brief: Header for the RPC callset ad9361, the remote control of the RFIC.
*******************************************************************************/
#ifndef AD9361_RPC_H
#define AD9361_RPC_H

#include <stdint.h>
#include "ProtoRpc.h"
#include "ProtoRpcHeader.pb.h"
#include "ad9361_rpc.pb.h"

extern CallsetInfo ad9361_Callset_info;

/******************************************************************************
    [docexport ad9361_rpc_resolver]
*//**
    @brief Resolver function for the callset ad9361.
    @param[in] call_frame  Pointer to the unpacked call frame object.
    @param[out] which_msg  Output which_msg was requested.
    @return The handler of the message. NULL if there is no handler.
******************************************************************************/
ProtoRpc_handler *
ad9361_rpc_resolver(void *call_frame, uint32_t *which_msg);
#endif
