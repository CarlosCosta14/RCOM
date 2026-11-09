// RCOM 2026/2027
//
// Application layer protocol implementation

#include "application_layer.h"
#include "link_layer.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

// Packet types (C field)
#define C_START 1
#define C_DATA 2
#define C_END 3

// TLV parameter types
#define T_SIZE 0
#define T_NAME 1

// Max bytes of file data per DATA packet (C + L2 + L1 take 3 bytes)
#define DATA_CHUNK (MAX_PAYLOAD_SIZE - 3)

// Builds a START (c = C_START) or END (c = C_END) control packet.
// Returns the packet size.
static int buildControlPacket(unsigned char c, long fileSize, const char *name, unsigned char *packet)
{
    int nameLen = strlen(name);
    if (nameLen > MAX_PAYLOAD_SIZE - 9)
        nameLen = MAX_PAYLOAD_SIZE - 9;
    if (nameLen > 255)
        nameLen = 255;

    // C, file size TLV (most significant byte first), file name TLV (value added below)
    unsigned char header[9] = {
        c,
        T_SIZE, 4,
        (fileSize >> 24) & 0xFF,
        (fileSize >> 16) & 0xFF,
        (fileSize >> 8) & 0xFF,
        fileSize & 0xFF,
        T_NAME, nameLen
    };

    memcpy(packet, header, 9);
    memcpy(packet + 9, name, nameLen);
    return 9 + nameLen;
}

static void sendFile(LinkLayer llParameters, const char *filename)
{
    FILE *f = fopen(filename, "rb");
    if (f == NULL)
    {
        perror("fopen");
        return;
    }
    fseek(f, 0, SEEK_END);
    long fileSize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (llOpenTx(llParameters) < 0)
    {
        printf("llOpenTx failed\n");
        fclose(f);
        return;
    }

    // Starts after llOpenTx so that only the data transfer is measured
    struct timespec startTime, endTime;
    clock_gettime(CLOCK_MONOTONIC, &startTime);

    unsigned char packet[MAX_PAYLOAD_SIZE];

    int len = buildControlPacket(C_START, fileSize, filename, packet);
    if (llSend(packet, len) < 0)
    {
        printf("Failed to send START packet\n");
        llCloseTx();
        fclose(f);
        return;
    }
    printf("Sending %s (%ld bytes)\n", filename, fileSize);

    long sent = 0;
    while (1)
    {
        // The first 3 bytes are reserved for the packet header
        int k = fread(packet + 3, 1, DATA_CHUNK, f);
        if (k <= 0)
            break;

        packet[0] = C_DATA;
        packet[1] = (k >> 8) & 0xFF;
        packet[2] = k & 0xFF;

        if (llSend(packet, k + 3) < 0)
        {
            printf("Transfer failed after %ld of %ld bytes\n", sent, fileSize);
            llCloseTx();
            fclose(f);
            return;
        }
        sent += k;
    }

    len = buildControlPacket(C_END, fileSize, filename, packet);
    if (llSend(packet, len) < 0)
        printf("Failed to send END packet\n");
    else
    {
        // Calculate transfer time and speed
        clock_gettime(CLOCK_MONOTONIC, &endTime);
        double seconds = (endTime.tv_sec - startTime.tv_sec) +
                         (endTime.tv_nsec - startTime.tv_nsec) / 1e9;
        double R = sent * 8 / seconds; // Received bits per second
        printf("File sent: %ld bytes\n", sent);
        printf("Transfer time: %.3f s | R = %.1f bit/s | S = R/C = %.4f\n", 
                seconds, R, R / llParameters.baudRate);
    }

    llCloseTx();
    fclose(f);
}

static void receiveFile(LinkLayer llParameters, const char *filename)
{
    if (llOpenRx(llParameters) < 0)
    {
        printf("llOpenRx failed\n");
        return;
    }

    FILE *f = fopen(filename, "wb");
    if (f == NULL)
    {
        perror("fopen");
        llCloseRx();
        return;
    }

    unsigned char packet[MAX_PAYLOAD_SIZE];
    unsigned char startPacket[MAX_PAYLOAD_SIZE];
    long expectedSize = -1;
    long written = 0;
    int startLen = 0;

    while (1)
    {
        int n = llReceive(packet);
        if (n < 0)
        {
            printf("llReceive failed\n");
            break;
        }
        if (n == 0)
            continue;

        if (packet[0] == C_START)
        {
            // Save the START packet for later verification
            memcpy(startPacket, packet, n);
            startLen = n;
            // Walk the TLV parameters
            int pos = 1;
            while (pos + 1 < n)
            {
                unsigned char t = packet[pos];
                unsigned char l = packet[pos + 1];
                unsigned char *v = packet + pos + 2;
                if (pos + 2 + l > n)
                    break;

                if (t == T_SIZE)
                {
                    expectedSize = 0;
                    for (int i = 0; i < l; i++)
                        expectedSize = (expectedSize << 8) | v[i];
                }
                else if (t == T_NAME)
                    printf("Receiving file: %.*s\n", l, v);

                pos += 2 + l;
            }
            printf("File size: %ld bytes\n", expectedSize);
        }
        else if (packet[0] == C_DATA)
        {
            if (n < 3)
                continue;
            // The size in the header must match what was actually received
            int k = 256 * packet[1] + packet[2];
            if (k != n - 3)
            {
                printf("Bad data packet size (%d, expected %d)\n", k, n - 3);
                continue;
            }
            fwrite(packet + 3, 1, k, f);
            written += k;
        }
        else if (packet[0] == C_END)
        {
            // Verify that the END packet matches the START packet
            if(n != startLen || memcmp(packet + 1, startPacket + 1, n - 1) != 0)
                printf("END packet does not match START packet\n");
            break;
        }
    }

    if (written == expectedSize)
        printf("File received: %ld bytes\n", written);
    else
        printf("Warning: received %ld bytes, expected %ld\n", written, expectedSize);

    fclose(f);
    llCloseRx();
}

void applicationLayer(const char *serialPort, const char *role, int baudRate,
                      int nTries, int timeout, const char *filename)
{
    LinkLayer llParameters = {
        .baudRate = baudRate,
        .nRetransmissions = nTries,
        .timeout = timeout,
    };
    strcpy(llParameters.serialPort, serialPort);

    if (strcmp(role, "tx") == 0)
        sendFile(llParameters, filename);
    else if (strcmp(role, "rx") == 0)
        receiveFile(llParameters, filename);
    else
        printf("Invalid role: %s. Must be 'tx' or 'rx'.\n", role);
}
