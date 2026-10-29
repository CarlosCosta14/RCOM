// RCOM 2026/2027
//
// Application layer protocol implementation

#include "application_layer.h"
#include "link_layer.h"

#include <stdio.h>
#include <string.h>

void applicationLayer(const char *serialPort, const char *role, int baudRate,
                      int nTries, int timeout, const char *filename)
{
    // ----------------------------------------------------
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

    LinkLayer llParameters = {
        .baudRate = baudRate,
        .nRetransmissions = nTries,
        .timeout = timeout,
    };
    strcpy(llParameters.serialPort, serialPort);

    if (strcmp(role, "tx") == 0)
    {
        if(llOpenTx(llParameters) < 0)
        {
            printf("Failed to establish connection\n");
            return;
        }

        // TEMPORARY TEST (M3): send 3 short messages through the link layer
        const char *messages[] = {"Hello RCOM!", "Second frame", "Third frame"};
        for (int i = 0; i < 3; i++)
        {
            if (llSend((const unsigned char *)messages[i], strlen(messages[i]) + 1) < 0)
            {
                printf("llSend failed\n");
                break;
            }
        }

        llCloseTx();
    }
    else if (strcmp(role, "rx") == 0)
    {
        if(llOpenRx(llParameters) < 0)
        {
            printf("Failed to establish connection\n");
            return;
        }

        // TEMPORARY TEST (M3): receive 3 short messages and print them
        unsigned char packet[MAX_PAYLOAD_SIZE];
        for (int i = 0; i < 3; i++)
        {
            int size = llReceive(packet);
            if (size < 0)
                break;
            printf("Packet received (%d bytes): %s\n", size, packet);
        }

        llCloseRx();
    }
    else
    {
        printf("Invalid role: %s. Must be 'tx' or 'rx'.\n", role);
        return;
    }
}
