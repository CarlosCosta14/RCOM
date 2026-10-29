// RCOM 2026/2027
//
// Link layer protocol implementation

#include "link_layer.h"
#include "serial_port.h"

#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

// MISC
#define _POSIX_SOURCE 1 // POSIX compliant source
#define BUF_SIZE 5
#define FLAG 0x7E
#define A_TX 0x03
#define A_RX 0x01
#define C_SET 0x03
#define C_UA 0x07
#define C_DISC 0x0B
#define C_RR0  0xAA
#define C_RR1  0xAB
#define C_REJ0 0x54
#define C_REJ1 0x55
#define C_I0 0x00
#define C_I1 0x80
#define ESC 0x7D

#define C_RR(n)  ((n) ? C_RR1 : C_RR0)
#define C_REJ(n) ((n) ? C_REJ1 : C_REJ0)


#define FRAME_OK 0
#define FRAME_BCC2_ERROR 1
#define FALSE 0
#define TRUE 1

#define MAX_FRAME_SIZE (4 + 2 * (MAX_PAYLOAD_SIZE + 1) + 1)

static LinkLayer params;
static int txNs = 0;
static int rxExpected = 0;
static int discReceived = FALSE;

static struct
{
    int framesSent;      // Tx: I frames written (including retransmissions)
    int retransmissions; // Tx: I frames written again
    int timeouts;        // Tx: timeouts while waiting for RR/REJ
    int rejReceived;     // Tx: REJ frames received
    int framesReceived;  // Rx: new I frames accepted
    int rejSent;         // Rx: REJ frames sent
    int duplicates;      // Rx: duplicate I frames received
} stats;

volatile int alarmEnabled = FALSE;
volatile int alarmCount = 0;

typedef enum { START, FLAG_RCV, A_RCV, C_RCV, BCC_OK, DATA, STOP_ST } State;

int isSupervision(unsigned char c){
    if (c == C_SET || c == C_UA || c == C_DISC || c == C_RR0 || c == C_RR1 || c == C_REJ0 || c == C_REJ1)
    { 
        return TRUE;
    }
    else{
        return FALSE;
    }
}

State stateMachineStep (State state, unsigned char byte, unsigned char a, unsigned char *c){
    switch (state)
        {
        case START:
            if (byte == FLAG)
                state = FLAG_RCV;
            break;
        case FLAG_RCV:
            if (byte == a)
                state = A_RCV;
            else if (byte != FLAG)
                state = START;
            break;
        case A_RCV:
            if (isSupervision(byte))
            {
                *c = byte;
                state = C_RCV;
            }
            else if (byte == FLAG)
                state = FLAG_RCV;
            else 
                state = START;
            break;
        case C_RCV:
            if (byte == (a ^ *c))
                state = BCC_OK;
            else if (byte == FLAG)
                state = FLAG_RCV;
            else
                state = START;
            break;
        case BCC_OK:
            if (byte == FLAG)
                state = STOP_ST;
            else state = START;
            break;
        case DATA:
            break;
        case STOP_ST:
            break;
        }
    return state;
}

static int sendSupervisionFrame(unsigned char a, unsigned char c)
{
    unsigned char buf[BUF_SIZE] = {FLAG, a, c, a ^ c, FLAG};
    return writeBytesSerialPort(buf, BUF_SIZE);
}

static int readSupervisionFrame(unsigned char a, unsigned char *cOut, int useTimeout)
{
    State state = START;

    while (state != STOP_ST)
    {
        if (useTimeout && alarmEnabled == FALSE)
            return -1;
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0) continue;
        state = stateMachineStep (state, byte, a, cOut);
    }
    return 0;
}

static int stuffBytes(const unsigned char *in, int n, unsigned char *out)
{
    int j=0;
    for (int i= 0; i < n; i++)
    {
        if (in[i]== FLAG){
            out[j] = ESC; 
            j++;
            out[j] = FLAG ^ 0x20;
            j++;
        }
        else if(in[i] == ESC){
            out[j] = ESC;
            j++;
            out[j] = ESC ^ 0x20;
            j++;
        }
        else{
            out[j]= in[i];
            j++;
        }
    }
    return j;
}

void alarmHandler(int signal)
{
    alarmEnabled = FALSE;
    alarmCount++;

    printf("Alarm #%d received\n", alarmCount);
}

void setupAlarm(){
    struct sigaction act = {0};
    act.sa_handler = &alarmHandler;
    if (sigaction(SIGALRM, &act, NULL) == -1)
    {
        perror("sigaction");
        exit(1);
    }
}

static int readFrame(unsigned char *cOut, unsigned char *data, int *dataLen)
{
    // Every return happens right after a FLAG; that FLAG may also open the next
    // frame (e.g. a frame cut in the middle), so start as if a FLAG was just read.
    State state = FLAG_RCV;
    int len = 0;
    int escaped = FALSE;

    while (TRUE)
    {
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0) continue;

        switch (state){
        case START:
            if (byte == FLAG)
                state = FLAG_RCV;
            break;
        case FLAG_RCV:
            if (byte == A_TX)
                state = A_RCV;
            else if (byte != FLAG)
                state = START;
            break;
        case A_RCV:
            if (isSupervision(byte) || byte == C_I0 || byte == C_I1)
            {
                *cOut = byte;
                state = C_RCV;
            }
            else if (byte == FLAG)
                state = FLAG_RCV;
            else 
                state = START;
            break;
        case C_RCV:
            if (byte == (A_TX ^ *cOut))
                state = BCC_OK;
            else if (byte == FLAG)
                state = FLAG_RCV;
            else
                state = START;
            break;
        case BCC_OK:
            if (isSupervision(*cOut) && byte == FLAG)
            {
                *dataLen = 0;
                return FRAME_OK;
            }
            else if (isSupervision(*cOut))
                state = START;
            else if ((*cOut == C_I0 || *cOut == C_I1) && byte == FLAG)
                state = FLAG_RCV;
            else if ((*cOut == C_I0 || *cOut == C_I1) && byte == ESC){
                escaped = TRUE;
                state = DATA;
            }
            else{
                data[len++]= byte;
                state = DATA;
            }
            break;
        case DATA:
            if (byte == FLAG)
            {   
                if(len < 1)
                {
                    state = FLAG_RCV;
                    len = 0;
                    escaped = FALSE;
                    break;
                }
                unsigned char BCC2 = data[len-1];
                *dataLen = len - 1;

                unsigned char x=0;
                for (int i = 0; i<*dataLen; i++){
                    x ^= data[i];
                }
                if (x == BCC2)
                    return FRAME_OK;
                return FRAME_BCC2_ERROR;
            }
            else if (byte == ESC)
            {
                escaped = TRUE;
            }
            else
            {
                if (len >= MAX_PAYLOAD_SIZE + 1)
                {
                    state = START;
                    len = 0;
                    escaped = FALSE;
                    break;
                }
                if(escaped) {byte ^= 0x20; escaped = FALSE;}
                data[len++] = byte;
            }    
            break;
        case STOP_ST:
            break;
        }
    }
}
////////////////////////////////////////////////
// LLOPEN
////////////////////////////////////////////////
int llOpenTx(LinkLayer llParameters)
{
    params = llParameters;
    // ----------------------------------------------------
    // This example code shows how to open the serial port and send a string.
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

    if (openSerialPort(params.serialPort, params.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", params.serialPort);

    // In non-canonical mode, '\n' does not end the writing.
    // Test this condition by placing a '\n' in the middle of the buffer.
    // The whole buffer must be sent even with the '\n'.
    setupAlarm();

    alarmCount = 0;
    int success = FALSE;

    while (alarmCount <= params.nRetransmissions)
    {
        int bytes = sendSupervisionFrame(A_TX,C_SET);

        if(alarmEnabled == FALSE) {
            alarm(params.timeout);
            alarmEnabled = TRUE;
        }
        printf("%d bytes written to serial port\n", bytes);

        // Wait until all bytes have been written to the serial port
        unsigned char c;
        while(TRUE)
        {
            if(readSupervisionFrame(A_TX,&c,TRUE)<0)
                break;
            if (c == C_UA)
            {
                alarm(0);
                alarmEnabled = FALSE;
                success = TRUE;
                break;
            }
        }
        if (success == TRUE) break;
    }


    if (success == FALSE){

        printf("UA not received, giving up\n");
        if (closeSerialPort() < 0)
        {
            perror("closeSerialPort");
            return -1;
        }
        return -1;   
    }
   
    return 0;
}

int llOpenRx(LinkLayer llParameters)
{
    params = llParameters;
    // ----------------------------------------------------
    // This example code shows how to open the serial port and receive a string.
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

    if (openSerialPort(params.serialPort, params.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", params.serialPort);

    setupAlarm();

    unsigned char c;
    do{
        readSupervisionFrame(A_TX, &c , FALSE);
    } while (c != C_SET);

    printf("SET frame received\n");

    if(sendSupervisionFrame(A_TX,C_UA) < 0) return -1;    
    return 0;
}

////////////////////////////////////////////////
// LLSEND
////////////////////////////////////////////////
int llSend(const unsigned char *buf, int bufSize)
{
    if (bufSize > MAX_PAYLOAD_SIZE || bufSize <= 0)
        return -1;

 
    unsigned char BCC2_S = 0;

    for (int i = 0; i< bufSize; i++){
        BCC2_S ^= buf[i];
    }
    
    unsigned char c = (txNs == 0) ? C_I0 : C_I1;
    unsigned char frame[MAX_FRAME_SIZE] = {FLAG, A_TX, c, A_TX ^ c};

    int n = 4;
    n += stuffBytes(buf, bufSize, frame + n);
    n += stuffBytes(&BCC2_S, 1, frame + n);
    frame[n++] = FLAG;

    int attempts = 0;

    // 1 transmission + nRetransmissions retries
    while (attempts <= params.nRetransmissions)
    {
        if (writeBytesSerialPort(frame,n) < 0)
            return -1;

        stats.framesSent++;
        if (attempts > 0)
            stats.retransmissions++;
        attempts++;
        alarm(params.timeout);
        alarmEnabled = TRUE;

        unsigned char resp;

        while (TRUE)
        {
            if(readSupervisionFrame(A_TX, &resp, TRUE) < 0)
            {
                stats.timeouts++;
                break;
            }

            if(resp == C_RR(1- txNs))
            {
                alarm(0);
                alarmEnabled = FALSE;
                txNs = 1 - txNs;
                return bufSize;
            }
            if(resp == C_REJ(txNs))
            {
                alarm(0);
                alarmEnabled = FALSE;
                stats.rejReceived++;
                break;
            }
        }
    }
    return -1;
}

////////////////////////////////////////////////
// LLRECEIVE
////////////////////////////////////////////////
int llReceive(unsigned char *packet)
{
    unsigned char frameData[MAX_PAYLOAD_SIZE +1];
    unsigned char c;
    int len;

    while(TRUE)
    {
        int r = readFrame(&c, frameData, &len);

        if(c == C_SET)
        {
            if(sendSupervisionFrame(A_TX,C_UA) < 0) return -1;
            continue;
        }
        if (c == C_DISC)
        {
            discReceived = TRUE;
            return -1;
        }
        if (c!= C_I0 && c != C_I1)
            continue;

        int ns = (c == C_I1) ? 1 : 0;

        if (ns != rxExpected)
        {
            stats.duplicates++;
            if(sendSupervisionFrame(A_TX,C_RR(rxExpected)) < 0) return -1;
            continue;
        }
        if (r == FRAME_BCC2_ERROR)
        {
            stats.rejSent++;
            if(sendSupervisionFrame(A_TX,C_REJ(ns)) < 0) return -1;
            continue;
        }
        memcpy(packet, frameData, len);
        stats.framesReceived++;
        rxExpected = 1 - rxExpected;
        if (sendSupervisionFrame(A_TX, C_RR(rxExpected)) < 0)
            return -1;
        return len;
    }
    return 0;
}

////////////////////////////////////////////////
// LLCLOSE
////////////////////////////////////////////////
int llCloseTx()
{
    int attempts = 0;
    int success = FALSE;

    while (attempts <= params.nRetransmissions)
    {
        sendSupervisionFrame(A_TX,C_DISC);

        attempts++;
        alarm(params.timeout);
        alarmEnabled = TRUE;

        unsigned char c;
        while(TRUE)
        {
            if (readSupervisionFrame(A_RX, &c, TRUE) < 0)
                break;

            if (c == C_DISC)
            {
                alarm(0);
                alarmEnabled = FALSE;
                success = TRUE;
                break;
            }
        }
        if (success)
            break;
    }
    if (success)
        sendSupervisionFrame(A_RX, C_UA);
    else
        printf("DISC not recieved from RX\n");

    printf("\n--- Tx statistics ---\n"
           "I frames sent:    %d\n"
           "Retransmissions:  %d\n"
           "Timeouts:         %d\n"
           "REJ received:     %d\n\n",
           stats.framesSent, stats.retransmissions, stats.timeouts, stats.rejReceived);

     // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }
    

    printf("Serial port %s closed\n", params.serialPort);

    return success ? 0 : -1;

}

int llCloseRx()
{
    if(!discReceived)
    {
        unsigned char c;
        unsigned char frameData[MAX_PAYLOAD_SIZE +1];
        int len;
        while (TRUE)
        {
            readFrame(&c, frameData, &len);
            if (c == C_DISC)
                break;
            if (c == C_I0 || c == C_I1)
            {
                stats.duplicates++;
                if(sendSupervisionFrame(A_TX,C_RR(rxExpected)) < 0) return -1;
                continue;
            }
        }
    }
    int attempts = 0;
    int success = FALSE;

    while (attempts <= params.nRetransmissions)
    {
        sendSupervisionFrame(A_RX, C_DISC);

        attempts++;
        alarm(params.timeout);
        alarmEnabled = TRUE;

        unsigned char c;
        while(TRUE)
        {
            if (readSupervisionFrame(A_RX, &c, TRUE) < 0)
                break;

            if (c == C_UA)
            {
                alarm(0);
                alarmEnabled = FALSE;
                success = TRUE;
                break;
            }
        }
        if (success)
            break;  
    }
    if(!success)
        printf("UA not received from Tx\n");

    printf("\n--- Rx statistics ---\n"
           "I frames accepted: %d\n"
           "REJ sent:          %d\n"
           "Duplicates:        %d\n\n",
           stats.framesReceived, stats.rejSent, stats.duplicates);

    // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }

    printf("Serial port %s closed\n", params.serialPort);


    return success ? 0:-1;
}
