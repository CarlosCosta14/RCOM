// RCOM 2026/2027
//
// Link layer protocol implementation

#include "link_layer.h"
#include "serial_port.h"

#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdlib.h>

// MISC
#define _POSIX_SOURCE 1 // POSIX compliant source
#define BUF_SIZE 5
#define FLAG 0x7E
#define A_TX 0x03
#define A_RX 0x01
#define C_SET 0x03
#define C_UA 0x07

#define FALSE 0
#define TRUE 1

static LinkLayer params;

typedef enum { START, FLAG_RCV, A_RCV, C_RCV, BCC_OK, STOP_ST } State;

State stateMachineStep (State state, unsigned char byte, unsigned char a, unsigned char c){
    switch (state){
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
            if (byte == c)
                state = C_RCV;
            else if (byte == FLAG)
                state = FLAG_RCV;
            else 
                state = START;
            break;
        case C_RCV:
            if (byte == (a ^ c))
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
        case STOP_ST:
            break;
        
    }
    return state;
}
volatile int alarmEnabled = FALSE;
volatile int alarmCount = 0;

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

    // Create string to send
    unsigned char buf[BUF_SIZE] = {FLAG, A_TX, C_SET, A_TX ^ C_SET, FLAG};

    // In non-canonical mode, '\n' does not end the writing.
    // Test this condition by placing a '\n' in the middle of the buffer.
    // The whole buffer must be sent even with the '\n'.
    setupAlarm();

    alarmCount = 0;
    int success = FALSE;

    while (alarmCount < params.nRetransmissions)
    {
        int bytes = writeBytesSerialPort(buf, BUF_SIZE);

        if(alarmEnabled == FALSE) {
            alarm(params.timeout);
            alarmEnabled = TRUE;
        }
        printf("%d bytes written to serial port\n", bytes);

        // Wait until all bytes have been written to the serial port


        State state = START;


        while (state != STOP_ST && alarmEnabled == TRUE)
        {
            // Read one byte from serial port.
            // NOTE: You must check how many bytes were actually read by reading the return value.
            // In this example, we assume that the byte is always read, which may not be true.
            unsigned char byte;
            if (readByteSerialPort(&byte) <= 0) continue;
            state = stateMachineStep (state, byte, A_TX, C_UA);
        }

        if (state == STOP_ST) {
            alarm(0);
            alarmEnabled = FALSE;
            success = TRUE;
            break;
        }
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

    // Read from serial port until the 'z' char is received.

    // NOTE: This while() cycle is a simple example showing how to read from the serial port.
    // It must be changed in order to respect the specifications of the protocol indicated in the Lab guide.

    State state = START;

    while (state != STOP_ST)
    {
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0)
            continue;
        state = stateMachineStep(state, byte, A_TX, C_SET);
    }

    printf("SET frame received\n");

    unsigned char buf[BUF_SIZE] = {FLAG, A_TX, C_UA, A_TX ^ C_UA, FLAG};

    if(writeBytesSerialPort(buf, BUF_SIZE) < 0) return -1;    
    return 0;
}

////////////////////////////////////////////////
// LLSEND
////////////////////////////////////////////////
int llSend(const unsigned char *buf, int bufSize)
{
    // TODO: Implement this function

    return 0;
}

////////////////////////////////////////////////
// LLRECEIVE
////////////////////////////////////////////////
int llReceive(unsigned char *packet)
{
    // TODO: Implement this function

    return 0;
}

////////////////////////////////////////////////
// LLCLOSE
////////////////////////////////////////////////
int llCloseTx()
{
     // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }

    printf("Serial port %s closed\n", params.serialPort);

    return 0;

}

int llCloseRx()
{
    // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }

    printf("Serial port %s closed\n", params.serialPort);


    return 0;
}
