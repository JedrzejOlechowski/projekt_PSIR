#include <ZsutEthernet.h>
#include <ZsutEthernetUdp.h>
#include <ZsutFeatures.h>
#include <math.h> 
#include "alp_protocol.h" 

// =============================================================
// Konfiguracja węzła (MAC i Port muszą być unikalne dla każdego urządzenia)
// =============================================================
byte mac[] = {0x00, 0xAA, 0xBB, 0xCC, 0xDE, 0x02};
unsigned int localPort = 8889;
// =============================================================

// Adres IP serwera
ZsutIPAddress serverIP(192, 168, 56, 101); 
unsigned int serverPort = 8888;

// Obsługa Endianness (konwersja kolejności bajtów)
#define htons(x) ( ((x)<<8) | (((x)>>8)&0xFF) )
#define ntohs(x) htons(x)
unsigned long htonl(unsigned long x) {
    return ( ((x)<<24 & 0xFF000000UL) | ((x)<< 8 & 0x00FF0000UL) | ((x)>> 8 & 0x0000FF00UL) | ((x)>>24 & 0x000000FFUL) );
}
#define ntohl(x) htonl(x)

ZsutEthernetUDP Udp;
alp_packet_t txPacket;
alp_packet_t rxPacket;

enum State { REGISTERING, IDLE, COMPUTING, FINISHED };
State currentState = REGISTERING;

uint16_t myId = 0;
unsigned long lastRegisterTime = 0;

// Stan żółwia
float currentX = 0.0;
float currentY = 0.0;
float currentAngle = 0.0; 
float angleStep = 90.0;

// Bufor L-Systemu
#define MAX_L_STRING 300
char stringBufferA[MAX_L_STRING]; 
char stringBufferB[MAX_L_STRING];
char* currentString; 

int stringIndex = 0;
int maxIndex = 0;
int16_t myZoneMin = 0;
int16_t myZoneMax = 0;

// Stos dla rozgałęzień
struct StackNode { float x, y, angle; } stack[10];
int stackPtr = 0;

// Buforowanie danych graficznych
alp_data_payload_t chunkBuffer;
int chunkIndex = 0;

void setup() {
    Serial.begin(115200);
    ZsutEthernet.begin(mac);
    Udp.begin(localPort);
    Serial.println("Node started.");
    
    memset(stringBufferA, 0, sizeof(stringBufferA));
    memset(stringBufferB, 0, sizeof(stringBufferB));
    currentString = stringBufferA; 
    memset(&chunkBuffer, 0, sizeof(chunkBuffer));
}

void sendPacket(uint8_t type, uint16_t payload_len) {
    txPacket.header.magic[0] = 'A'; txPacket.header.magic[1] = 'L';
    txPacket.header.magic[2] = 'P'; txPacket.header.magic[3] = '1';
    txPacket.header.type = type;
    txPacket.header.client_id = myId;
    txPacket.header.seq_id++;
    txPacket.header.payload_len = payload_len;
    
    Udp.beginPacket(serverIP, serverPort);
    Udp.write((uint8_t*)&txPacket, sizeof(alp_header_t) + payload_len);
    Udp.endPacket();
}

void flushChunk() {
    if (chunkIndex > 0) {
        chunkBuffer.count = chunkIndex;
        memcpy(&txPacket.body.data, &chunkBuffer, sizeof(chunkBuffer));
        sendPacket(MSG_TYPE_DATA, sizeof(alp_data_payload_t));
        chunkIndex = 0;
    }
}

// Algorytm rozwijania L-Systemu
void expandLSystem(char* axiom, char* ruleF, char* ruleX, int iterations) {
    char* src = stringBufferA;
    char* dst = stringBufferB;
    
    strcpy(src, axiom);
    
    for(int i=0; i<iterations; i++) {
        int dstIdx = 0;
        int srcLen = strlen(src);
        
        for(int k=0; k<srcLen; k++) {
            char c = src[k];
            
            if(c == 'F') {
                int ruleLen = strlen(ruleF);
                if(dstIdx + ruleLen < (MAX_L_STRING - 1)) {
                    strcpy(&dst[dstIdx], ruleF);
                    dstIdx += ruleLen;
                }
            } 
            else if (c == 'X') {
                int ruleLen = strlen(ruleX);
                if (ruleLen > 0) {
                    if(dstIdx + ruleLen < (MAX_L_STRING - 1)) {
                        strcpy(&dst[dstIdx], ruleX);
                        dstIdx += ruleLen;
                    }
                } else {
                    if(dstIdx < (MAX_L_STRING - 1)) dst[dstIdx++] = c;
                }
            }
            else {
                if(dstIdx < (MAX_L_STRING - 1)) {
                    dst[dstIdx] = c;
                    dstIdx++;
                }
            }
        }
        dst[dstIdx] = '\0';
        char* temp = src; src = dst; dst = temp;
    }
    
    currentString = src;
    Serial.print("Expanded len: "); Serial.println(strlen(currentString));
}

void loop() {
    int packetSize = Udp.parsePacket();
    if (packetSize > 0) {
        Udp.read((char*)&rxPacket, sizeof(rxPacket));
        if (rxPacket.header.magic[0] == 'A') {
            if (rxPacket.header.type == MSG_TYPE_ACK && currentState == REGISTERING) {
                myId = rxPacket.header.client_id;
                currentState = IDLE;
                Serial.print("Registered! ID: "); Serial.println(myId);
            }
            else if (rxPacket.header.type == MSG_TYPE_JOB) {
                 // Odbiór zadania i konwersja Fixed Point -> Float
                 int32_t sx = ntohl(rxPacket.body.job.start_x);
                 int32_t sy = ntohl(rxPacket.body.job.start_y);
                 int32_t sa = ntohl(rxPacket.body.job.start_angle);
                 int32_t as = ntohl(rxPacket.body.job.angle_step);
                 
                 currentX = (float)sx / ALP_SCALE;
                 currentY = (float)sy / ALP_SCALE;
                 currentAngle = (float)sa / ALP_SCALE;
                 angleStep = (float)as / ALP_SCALE;
                 
                 myZoneMin = ntohs(rxPacket.body.job.zone_min_x);
                 myZoneMax = ntohs(rxPacket.body.job.zone_max_x);
                 
                 int startIdx = ntohs(rxPacket.body.job.start_index);
                 int iters = rxPacket.body.job.iterations;
                 
                 char tempAxiom[20];
                 char tempRuleF[32];
                 char tempRuleX[32];
                 
                 strncpy(tempAxiom, rxPacket.body.job.axiom, 16); tempAxiom[16]=0;
                 strncpy(tempRuleF, rxPacket.body.job.rule_F, 30); tempRuleF[30]=0;
                 strncpy(tempRuleX, rxPacket.body.job.rule_X, 30); tempRuleX[30]=0;
                 
                 expandLSystem(tempAxiom, tempRuleF, tempRuleX, iters);
                 
                 stringIndex = startIdx;
                 maxIndex = strlen(currentString);
                 currentState = COMPUTING;
                 Serial.println("Job received.");
            }
        }
    }

    switch (currentState) {
        case REGISTERING:
            if (ZsutMillis() - lastRegisterTime > 2000) {
                lastRegisterTime = ZsutMillis();
                sendPacket(MSG_TYPE_REGISTER, 0);
                Serial.println("Sending REGISTER...");
            }
            break;
            
        case IDLE: 
            break;
            
        case COMPUTING:
            if (stringIndex >= maxIndex) {
                flushChunk();
                sendPacket(MSG_TYPE_COMPLETE, 0);
                currentState = IDLE;
                Serial.println("Done.");
                break;
            }

            char cmd = currentString[stringIndex];
            
            // F = Rysuj do przodu
            if (cmd == 'F') {
                float rad = currentAngle * M_PI / 180.0;
                float nextX = currentX + cos(rad) * 1.0; 
                float nextY = currentY + sin(rad) * 1.0; 

                // Wykrycie wyjścia ze strefy (Handover)
                if (nextX < myZoneMin || nextX >= myZoneMax) {
                    flushChunk();
                    
                    txPacket.body.handover.exit_x = htonl((int32_t)(nextX * ALP_SCALE));
                    txPacket.body.handover.exit_y = htonl((int32_t)(nextY * ALP_SCALE));
                    txPacket.body.handover.exit_angle = htonl((int32_t)(currentAngle * ALP_SCALE));
                    txPacket.body.handover.current_index = htons(stringIndex);
                    
                    sendPacket(MSG_TYPE_HANDOVER, sizeof(alp_handover_payload_t));
                    currentState = IDLE;
                    Serial.println("Handover.");
                } else {
                    currentX = nextX;
                    currentY = nextY;
                    chunkBuffer.coords[chunkIndex*2] = htons((int16_t)round(currentX));
                    chunkBuffer.coords[chunkIndex*2+1] = htons((int16_t)round(currentY));
                    chunkIndex++;
                    if(chunkIndex >= CHUNK_SIZE) flushChunk();
                    stringIndex++;
                }
            } 
            else if (cmd == '+') { currentAngle += angleStep; stringIndex++; }
            else if (cmd == '-') { currentAngle -= angleStep; stringIndex++; }
            else if (cmd == '[') {
                 if (stackPtr < 10) {
                    stack[stackPtr].x = currentX;
                    stack[stackPtr].y = currentY;
                    stack[stackPtr].angle = currentAngle;
                    stackPtr++;
                 }
                 stringIndex++;
            }
            else if (cmd == ']') {
                 if (stackPtr > 0) {
                    stackPtr--;
                    currentX = stack[stackPtr].x;
                    currentY = stack[stackPtr].y;
                    currentAngle = stack[stackPtr].angle;
                 }
                 stringIndex++;
            }
            else {
                // Inne znaki (np. X) ignorujemy przy rysowaniu
                stringIndex++;
            }
            
            delay(5);
            break;
    }
}
