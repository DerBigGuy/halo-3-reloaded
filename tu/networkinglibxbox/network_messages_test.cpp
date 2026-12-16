// networkinglibxbox/network_messages_test.obj: from the records 0x3f4038 0x3f4078
// @compiler xdk6130
// @flags /TP /O2 /Oc
#include "memory/bitstream.h"
#include "networking/messages/network_messages_test.h"
#if !defined(_XBOX) || defined(__clang__)
#include "networking/simulation_campaign_state.h"
#endif

// @address 0x40cd40 network_message_test_encode
extern "C" void network_message_test_encode(c_bitstream *packet, long message_storage_size, const void *message_storage)
{
    const s_network_message_test *message = (const s_network_message_test *)message_storage;
    packet->write_bool("in-sequence", message->in_sequence);
    packet->write_integer("id", message->id, 16);
#if !defined(_XBOX) || defined(__clang__)
    // Longer than retail's message: a predicted campaign's script commands (simulation_campaign_state.cpp) follow.
    if (message_storage_size > (long)sizeof(s_network_message_test))
        packet->write_raw_data("payload", message + 1, (message_storage_size - (long)sizeof(s_network_message_test)) * 8);
#endif
}

bool c_network_message_test::decode(c_bitstream *packet, long message_storage_size, void *message_storage)
{
    s_network_message_test *message = (s_network_message_test *)message_storage;
    message->in_sequence = packet->read_bool("in-sequence");
    message->id = packet->read_integer("id", 16);
#if !defined(_XBOX) || defined(__clang__)
    if (message_storage_size > (long)sizeof(s_network_message_test))
        packet->read_raw_data("payload", message + 1, (message_storage_size - (long)sizeof(s_network_message_test)) * 8);
#endif
    bool success = !packet->error_occurred();
    return success;
}
