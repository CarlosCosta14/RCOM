// RCOM 2026/2027
//
// Link layer protocol implementation

#include "link_layer.h"
#include "serial_port.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// MISC
#define _POSIX_SOURCE 1 // POSIX compliant source
#define BUF_SIZE 5
#define FLAG 0x7E
#define A_TX 0x03
#define A_RX 0x01
#define C_SET 0x03
#define C_UA 0x07
#define C_DISC 0x0B
#define C_RR0 0xAA
#define C_RR1 0xAB
#define C_REJ0 0x54
#define C_REJ1 0x55
#define C_I0 0x00 // Information frame with N(s) = 0
#define C_I1 0x80 // Information frame with N(s) = 1

// Alarm state, shared with the SIGALRM handler
volatile int alarmEnabled = FALSE; // TRUE while waiting for a reply, FALSE after a timeout
int alarmCount = 0;                // Number of timeouts that have occurred

static LinkLayer connectionParameters; // Connection parameters (serial port, baud rate, timeout, retransmissions)

// Stop-and-Wait sequence numbers (modulo 2)
static int txNs = 0;         // Tx: N(s) of the next I frame to send
static int rxExpectedNs = 0; // Rx: N(s) of the next I frame expected

// Called when the alarm set with alarm() expires (signal SIGALRM).
// Marks the timeout; it also interrupts a blocking read() on the serial port.
void alarmHandler(int signal)
{
    alarmEnabled = FALSE;
    alarmCount++;
    printf("Alarm #%d received\n", alarmCount);
}

// States of the supervision frame state machine
typedef enum
{
    START,    // Waiting for the opening FLAG
    FLAG_RCV, // FLAG received
    A_RCV,    // Address field received
    C_RCV,    // Control field received
    BCC_OK,   // BCC1 checked and correct
    DATA,     // I frames only: receiving data field + BCC2
    STOP      // Closing FLAG received: frame complete
} State;

// Returns TRUE if c is the control field of a supervision frame.
static int isSupervisionControl(unsigned char c)
{
    return c == C_SET || c == C_UA || c == C_DISC ||
           c == C_RR0 || c == C_RR1 || c == C_REJ0 || c == C_REJ1;
}

// Builds and sends the supervision frame [FLAG, A, C, A^C, FLAG].
// Returns the number of bytes written or -1 on error.
static int sendSupervisionFrame(unsigned char address, unsigned char control)
{
    unsigned char frame[BUF_SIZE] = {FLAG, address, control, address ^ control, FLAG};
    return writeBytesSerialPort(frame, BUF_SIZE);
}

// Reads bytes from the serial port, one at a time, until a valid supervision
// frame with the given address is received (state machine).
// Frames with a wrong header (address, control or BCC1) are silently ignored.
// If useAlarm is TRUE, gives up when the alarm fires (alarmEnabled == FALSE).
// Returns the control field of the received frame, or -1 on timeout/error.
static int readSupervisionFrame(unsigned char address, int useAlarm)
{
    State state = START;
    unsigned char control = 0;

    while (state != STOP)
    {
        if (useAlarm && !alarmEnabled)
            return -1; // Timeout

        unsigned char byte;
        int bytes = readByteSerialPort(&byte);
        if (bytes < 0 && !useAlarm)
        {
            perror("readByteSerialPort");
            return -1;
        }
        if (bytes <= 0)
            continue; // read() interrupted by the alarm (or no byte): re-check alarmEnabled

        switch (state)
        {
        case START:
            if (byte == FLAG)
                state = FLAG_RCV;
            break;
        case FLAG_RCV:
            if (byte == FLAG)
                state = FLAG_RCV; // Frames may start with several FLAGs
            else if (byte == address)
                state = A_RCV;
            else
                state = START;
            break;
        case A_RCV:
            if (byte == FLAG)
                state = FLAG_RCV;
            else if (isSupervisionControl(byte))
            {
                control = byte;
                state = C_RCV;
            }
            else
                state = START;
            break;
        case C_RCV:
            if (byte == FLAG)
                state = FLAG_RCV;
            else if (byte == (address ^ control))
                state = BCC_OK;
            else
            {
                printf("BCC1 error (A=0x%02X C=0x%02X BCC1=0x%02X): frame ignored\n",
                       address, control, byte);
                state = START;
            }
            break;
        case BCC_OK:
            if (byte == FLAG)
                state = STOP;
            else
                state = START;
            break;
        default: // STOP (loop ends) or DATA (not used for supervision frames)
            break;
        }
    }

    printf("Supervision frame received: A=0x%02X C=0x%02X\n", address, control);
    return control;
}

// Reads bytes from the serial port, one at a time, until an I frame with a
// valid header is received (state machine). Other frames are ignored.
// The data field (without BCC2) is stored in data, which must hold at least
// MAX_PAYLOAD_SIZE + 1 bytes, and the control field is stored in *control.
// Returns the number of data bytes, -2 if the header is valid but BCC2 is
// wrong (data must be discarded, *control is still valid), or -1 on error.
static int readInformationFrame(unsigned char *data, unsigned char *control)
{
    State state = START;
    int size = 0; // Bytes stored in data (data field + BCC2)

    while (TRUE)
    {
        unsigned char byte;
        int bytes = readByteSerialPort(&byte);
        if (bytes < 0)
        {
            perror("readByteSerialPort");
            return -1;
        }
        if (bytes == 0)
            continue;

        switch (state)
        {
        case START:
            if (byte == FLAG)
                state = FLAG_RCV;
            break;
        case FLAG_RCV:
            if (byte == FLAG)
                state = FLAG_RCV; // Frames may start with several FLAGs
            else if (byte == A_TX)
                state = A_RCV;
            else
                state = START;
            break;
        case A_RCV:
            if (byte == FLAG)
                state = FLAG_RCV;
            else if (byte == C_I0 || byte == C_I1)
            {
                *control = byte;
                state = C_RCV;
            }
            else
                state = START; // Not an I frame: ignored
            break;
        case C_RCV:
            if (byte == FLAG)
                state = FLAG_RCV;
            else if (byte == (A_TX ^ *control))
            {
                size = 0;
                state = DATA;
            }
            else
            {
                printf("BCC1 error in I frame: frame ignored\n");
                state = START;
            }
            break;
        case DATA:
            if (byte == FLAG)
            {
                if (size < 2)
                {
                    // No data, treat this FLAG as the start of a new frame
                    state = FLAG_RCV;
                    break;
                }

                // Closing FLAG: the last byte stored is BCC2
                size--;
                unsigned char bcc2 = 0;
                for (int i = 0; i < size; i++)
                    bcc2 ^= data[i]; // Compute BCC2 from the data field

                if (bcc2 != data[size])
                    return -2;
                return size;
            }
            if (size == MAX_PAYLOAD_SIZE + 1)
            {
                printf("I frame too long: frame ignored\n");
                state = START;
                break;
            }
            data[size++] = byte;
            break;
        default:
            state = START;
            break;
        }
    }
}


////////////////////////////////////////////////
// LLOPEN
////////////////////////////////////////////////
int llOpenTx(LinkLayer llParameters)
{

    connectionParameters = llParameters;

    if (openSerialPort(llParameters.serialPort, llParameters.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", llParameters.serialPort);

    // Install alarmHandler for SIGALRM. sa_flags = 0 (no SA_RESTART), so when
    // the alarm fires a blocking read() is interrupted (returns -1, errno = EINTR).
    struct sigaction act = {0};
    act.sa_handler = &alarmHandler;
    if (sigaction(SIGALRM, &act, NULL) == -1)
    {
        perror("sigaction");
        closeSerialPort();
        return -1;
    }

    int uaReceived = FALSE;
    alarmCount = 0;

    // 1 initial transmission + up to nRetransmissions retransmissions
    while (!uaReceived && alarmCount <= llParameters.nRetransmissions)
    {
        int bytes = sendSupervisionFrame(A_TX, C_SET);
        printf("SET sent (attempt %d, %d bytes)\n", alarmCount + 1, bytes);

        // Start the timer for this attempt
        alarmEnabled = TRUE;
        alarm(llParameters.timeout);

        // Read frames until the UA is received or the alarm fires
        while (alarmEnabled && !uaReceived)
        {
            if (readSupervisionFrame(A_TX, TRUE) == C_UA)
                uaReceived = TRUE;
        }
    }

    // Disable pending alarm, if any
    alarm(0);

    if (!uaReceived)
    {
        printf("UA not received after %d attempts. Giving up.\n", alarmCount);
        closeSerialPort();
        return -1;
    }

    printf("UA received. Connection established.\n");

    return 0;
}

int llOpenRx(LinkLayer llParameters)
{

    connectionParameters = llParameters;

    if (openSerialPort(llParameters.serialPort, llParameters.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", llParameters.serialPort);

    // Wait (without timeout) for a valid SET; other valid frames are ignored
    int control;
    do
    {
        control = readSupervisionFrame(A_TX, FALSE);
        if (control < 0)
        {
            closeSerialPort();
            return -1;
        }
    } while (control != C_SET);

    int bytes = sendSupervisionFrame(A_TX, C_UA);
    printf("UA sent (%d bytes)\n", bytes);

    return 0;
}

////////////////////////////////////////////////
// LLSEND
////////////////////////////////////////////////
int llSend(const unsigned char *buf, int bufSize)
{
    if (buf == NULL || bufSize <= 0 || bufSize > MAX_PAYLOAD_SIZE) //Reject invalid buffer sizes
    {
        printf("llSend: invalid buffer size %d\n", bufSize);
        return -1;
    }

    // Build the I frame: FLAG A C BCC1 D1..DN BCC2 FLAG
    unsigned char frame[MAX_PAYLOAD_SIZE + 6];
    unsigned char control = (txNs == 0) ? C_I0 : C_I1;
    int frameSize = 0;

    frame[frameSize++] = FLAG;
    frame[frameSize++] = A_TX;
    frame[frameSize++] = control;
    frame[frameSize++] = A_TX ^ control; // BCC1

    unsigned char bcc2 = 0;
    for (int i = 0; i < bufSize; i++)
    {
        frame[frameSize++] = buf[i]; //Copy data to frame
        bcc2 ^= buf[i]; //Compute BCC2
    }
    frame[frameSize++] = bcc2;
    frame[frameSize++] = FLAG;

    int bytes = writeBytesSerialPort(frame, frameSize);
    printf("I frame Ns=%d sent (%d data bytes, %d frame bytes)\n", txNs, bufSize, bytes);
    if (bytes != frameSize)
        return -1;

    // Wait for the acknowledgement RR(Nr = next Ns).
    // TODO (next step): retransmit on timeout / REJ.
    unsigned char expectedRR = (txNs == 0) ? C_RR1 : C_RR0;
    int acknowledged = FALSE;

    alarmEnabled = TRUE;
    alarm(connectionParameters.timeout);
    while (alarmEnabled && !acknowledged)
    {
        if (readSupervisionFrame(A_TX, TRUE) == expectedRR)
            acknowledged = TRUE;
    }
    alarm(0);

    if (!acknowledged)
    {
        printf("No RR received for I frame Ns=%d\n", txNs);
        return -1;
    }

    txNs = 1 - txNs; // Next frame uses the other sequence number
    return bufSize;
}

////////////////////////////////////////////////
// LLRECEIVE
////////////////////////////////////////////////
int llReceive(unsigned char *packet)
{
    unsigned char data[MAX_PAYLOAD_SIZE + 1]; // Data field + BCC2
    unsigned char control;

    while (TRUE)
    {
        int size = readInformationFrame(data, &control);
        if (size == -1)
            return -1;

        int ns = (control == C_I0) ? 0 : 1;

        if (size == -2) //BCC2 error: discard the data and wait for retransmission
        {
            // TODO (next step): answer REJ
            printf("BCC2 error in I frame Ns=%d: data discarded\n", ns);
            continue;
        }

        if (ns != rxExpectedNs)
        {
            // Duplicate (our RR was lost): discard the data but confirm again
            printf("Duplicate I frame Ns=%d: data discarded\n", ns);
            sendSupervisionFrame(A_TX, (rxExpectedNs == 0) ? C_RR0 : C_RR1);
            continue;
        }

        // New frame: deliver the data to the application and confirm it
        memcpy(packet, data, size);
        rxExpectedNs = 1 - rxExpectedNs; 
        sendSupervisionFrame(A_TX, (rxExpectedNs == 0) ? C_RR0 : C_RR1);
        printf("I frame Ns=%d received (%d data bytes), RR%d sent\n", ns, size, rxExpectedNs);
        return size;
    }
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

    printf("Serial port %s closed\n", connectionParameters.serialPort);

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

    printf("Serial port %s closed\n", connectionParameters.serialPort);

    return 0;
}