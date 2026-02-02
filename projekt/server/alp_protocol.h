#ifndef ALP_PROTOCOL_H
#define ALP_PROTOCOL_H

#include <stdint.h>

// Konfiguracja sieci
#define SERVER_PORT 8888
#define CLIENT_PORT 8888

// Typy wiadomości
#define MSG_TYPE_REGISTER   0x01
#define MSG_TYPE_ACK        0x02
#define MSG_TYPE_JOB        0x03
#define MSG_TYPE_DATA       0x04
#define MSG_TYPE_COMPLETE   0x05
#define MSG_TYPE_HANDOVER   0x06

// Stała do skalowania float -> int (Fixed Point)
#define ALP_SCALE 100.0f

// Rozmiar chunka danych graficznych
#define CHUNK_SIZE 16 

// Nagłówek wspólny
typedef struct __attribute__((packed)) {
    uint8_t magic[4];    // 'A', 'L', 'P', '1'
    uint8_t type;        
    uint16_t client_id;  
    uint16_t seq_id;     
    uint16_t payload_len;
} alp_header_t;

// Payload: Zlecenie (JOB)
typedef struct __attribute__((packed)) {
    int32_t start_x;      
    int32_t start_y;      
    int32_t start_angle;  
    int32_t angle_step;   
    int16_t zone_min_x;   
    int16_t zone_max_x;   
    uint16_t start_index; 
    uint8_t iterations;
    char axiom[16];       
    char rule_F[32];
    char rule_X[32];
} alp_job_payload_t;

// Payload: Dane (DATA)
typedef struct __attribute__((packed)) {
    int16_t coords[CHUNK_SIZE * 2]; 
    uint8_t count; 
} alp_data_payload_t;

// Payload: Przekazanie (HANDOVER)
typedef struct __attribute__((packed)) {
    int32_t exit_x;      
    int32_t exit_y;      
    int32_t exit_angle;  
    uint16_t current_index; 
} alp_handover_payload_t;

// Unia wszystkich pakietów
typedef struct __attribute__((packed)) {
    alp_header_t header;
    union {
        alp_job_payload_t job;
        alp_data_payload_t data;
        alp_handover_payload_t handover;
        uint8_t raw[140]; // Bufor o rozmiarze największego payloadu (JOB)
    } body;
} alp_packet_t;

#endif
