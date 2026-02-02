#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/time.h>
#include <sys/select.h>
#include <math.h>
#include "alp_protocol.h"

// --- KONFIGURACJA GŁÓWNA ---
#define SERVER_PORT 8888
#define VIRTUAL_W 60
#define VIRTUAL_H 60
#define MAX_NODES 4      
#define RETRY_TIMEOUT_MS 300 
#define MAX_EXPANSION_LEN 4000 
#define IDLE_TIMEOUT_MS 8000 // Czas bezczynności do automatycznego zakończenia

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- ZMIENNE DIAGNOSTYCZNE ---
long stats_total_msgs_sent = 0;
long stats_total_bytes_sent = 0;
long stats_total_msgs_rcvd = 0;
long stats_total_bytes_rcvd = 0;
int stats_games_completed = 0;

// --- STRUKTURY DANYCH ---
typedef struct {
    struct sockaddr_in addr;
    socklen_t addr_len;
    int id;
    int active;
    alp_packet_t last_job_packet;
    int pending_job_ack;
    long long last_job_sent_time; 
    int zone_min_x;
    int zone_max_x;
} ClientNode;

typedef struct {
    char axiom[32];
    char rule_F[32];
    char rule_X[32];
    int iterations;
    float angle_step;
} SimulationConfig;

ClientNode clients[MAX_NODES];
char canvas[VIRTUAL_H][VIRTUAL_W]; 
int registered_count = 0;
int simulation_started = 0;
int active_jobs = 0; 
long long last_system_activity = 0;

long long current_timestamp() {
    struct timeval te; gettimeofday(&te, NULL); return te.tv_sec*1000LL + te.tv_usec/1000;
}

void clear_canvas() {
    memset(canvas, '.', sizeof(canvas)); 
}

// Funkcja symulująca L-System (do podglądu instrukcji)
void print_expansion(SimulationConfig* cfg) {
    char* bufA = (char*)malloc(MAX_EXPANSION_LEN);
    char* bufB = (char*)malloc(MAX_EXPANSION_LEN);
    if(!bufA || !bufB) return;

    char* src = bufA;
    char* dst = bufB;
    strcpy(src, cfg->axiom);

    for(int i=0; i<cfg->iterations; i++) {
        int dstIdx = 0;
        int len = strlen(src);
        for(int k=0; k<len; k++) {
            char c = src[k];
            if (c == 'F') {
                int rLen = strlen(cfg->rule_F);
                if (dstIdx + rLen < MAX_EXPANSION_LEN - 1) {
                    strcpy(&dst[dstIdx], cfg->rule_F); dstIdx += rLen;
                }
            } else if (c == 'X') {
                if (strlen(cfg->rule_X) > 0) {
                    int rLen = strlen(cfg->rule_X);
                    if (dstIdx + rLen < MAX_EXPANSION_LEN - 1) {
                        strcpy(&dst[dstIdx], cfg->rule_X); dstIdx += rLen;
                    }
                } else if (dstIdx < MAX_EXPANSION_LEN - 1) dst[dstIdx++] = c;
            } else if (dstIdx < MAX_EXPANSION_LEN - 1) dst[dstIdx++] = c;
        }
        dst[dstIdx] = '\0';
        char* tmp = src; src = dst; dst = tmp;
    }

    printf("\n--- PRZELICZONA INSTRUKCJA ---\n");
    printf("Axiom:      %s\n", cfg->axiom);
    printf("Iterations: %d\n", cfg->iterations);
    
    if (strlen(src) > 150) {
        printf("WYNIK (skrot): %.150s ...\n", src);
    } else {
        printf("WYNIK: %s\n", src);
    }
    
    printf("Dlugosc:    %ld znakow (Wymagane pamieci w Emulatorze: >%ld)\n", strlen(src), strlen(src)+1);
    printf("------------------------------\n\n");
    free(bufA); free(bufB);
}

// Funkcja rysująca ostateczny wynik i statystyki
void draw_final_result() {
    stats_games_completed++; 

    printf("\n\n");
    printf("=== WYNIK KONCOWY (%dx%d) ===\n", VIRTUAL_W, VIRTUAL_H);
    for(int x=0; x<VIRTUAL_W+2; x++) printf("-");
    printf("\n");
    for (int y = 0; y < VIRTUAL_H; y++) {
        printf("|");
        for (int x = 0; x < VIRTUAL_W; x++) {
            if (canvas[y][x] == '#') printf("\033[1;32m#\033[0m"); 
            else printf(" "); 
        }
        printf("|\n");
    }
    for(int x=0; x<VIRTUAL_W+2; x++) printf("-");
    
    // Diagnostyka
    printf("\n\n[DIAGNOSTYKA SERWERA]\n");
    printf("Zakonczone symulacje: %d\n", stats_games_completed);
    printf("Wyslane pakiety:      %ld (%ld bajtow)\n", stats_total_msgs_sent, stats_total_bytes_sent);
    printf("Odebrane pakiety:     %ld (%ld bajtow)\n", stats_total_msgs_rcvd, stats_total_bytes_rcvd);
    if(stats_total_msgs_sent + stats_total_msgs_rcvd > 0) {
        double avg = (double)(stats_total_bytes_sent + stats_total_bytes_rcvd) / (stats_total_msgs_sent + stats_total_msgs_rcvd);
        printf("Srednia wielkosc:     %.2f bajtow/pakiet\n", avg);
    }
    printf("----------------------------------------\n\n");
}

int load_config(const char* filename, SimulationConfig* cfg) {
    FILE* f = fopen(filename, "r");
    if (!f) {
        printf("[INFO] Brak pliku config.txt.\n");
        exit(1);
    }
    fscanf(f, "%s", cfg->axiom);
    fscanf(f, "%s", cfg->rule_F);
    char tempX[32];
    if (fscanf(f, "%s", tempX) == 1 && strcmp(tempX, "NONE") != 0) strcpy(cfg->rule_X, tempX);
    else strcpy(cfg->rule_X, "");
    fscanf(f, "%d", &cfg->iterations);
    fscanf(f, "%f", &cfg->angle_step);
    fclose(f);
    return 1;
}

void send_packet_wrapper(int sockfd, alp_packet_t* pkt, ClientNode* client) {
    pkt->header.magic[0] = 'A'; pkt->header.magic[1] = 'L';
    pkt->header.magic[2] = 'P'; pkt->header.magic[3] = '1';
    
    size_t len = sizeof(alp_header_t) + pkt->header.payload_len;
    sendto(sockfd, pkt, len, 0, (struct sockaddr*)&client->addr, client->addr_len);
    
    stats_total_msgs_sent++;
    stats_total_bytes_sent += len;
}

void send_job(int sockfd, int client_idx, float start_x, float start_y, float angle, int start_index, SimulationConfig* cfg) {
    ClientNode* c = &clients[client_idx];
    alp_packet_t* pkt = &c->last_job_packet;
    memset(pkt, 0, sizeof(alp_packet_t));
    pkt->header.type = MSG_TYPE_JOB;
    pkt->header.client_id = c->id;
    pkt->header.payload_len = sizeof(alp_job_payload_t);
    
    pkt->body.job.start_x = htonl((int32_t)(start_x * ALP_SCALE));
    pkt->body.job.start_y = htonl((int32_t)(start_y * ALP_SCALE));
    pkt->body.job.start_angle = htonl((int32_t)(angle * ALP_SCALE));
    pkt->body.job.angle_step = htonl((int32_t)(cfg->angle_step * ALP_SCALE));
    pkt->body.job.zone_min_x = htons((int16_t)c->zone_min_x);
    pkt->body.job.zone_max_x = htons((int16_t)c->zone_max_x);
    pkt->body.job.start_index = htons((uint16_t)start_index);
    pkt->body.job.iterations = cfg->iterations;
    strncpy(pkt->body.job.axiom, cfg->axiom, 16);
    strncpy(pkt->body.job.rule_F, cfg->rule_F, 31);
    strncpy(pkt->body.job.rule_X, cfg->rule_X, 31);

    c->pending_job_ack = 1;
    c->last_job_sent_time = current_timestamp();
    send_packet_wrapper(sockfd, pkt, c);
}

int main(int argc, char *argv[]) {
    int sockfd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t addr_len = sizeof(client_addr);
    alp_packet_t rx_buffer;
    
    SimulationConfig config;
    const char* conf_file = (argc > 1) ? argv[1] : "config.txt";

    load_config(conf_file, &config);
    print_expansion(&config);
    clear_canvas();

    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) { perror("Socket"); exit(1); }
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(SERVER_PORT);

    if (bind(sockfd, (const struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) { perror("Bind"); exit(1); }
    
    printf("[SERWER] Oczekiwanie na %d wezlow...\n", MAX_NODES);

    while (1) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(sockfd, &readfds);
        struct timeval tv = {0, 10000};
        int activity = select(sockfd + 1, &readfds, NULL, NULL, &tv);

        long long now = current_timestamp();
        
        // Watchdog
        if (simulation_started && active_jobs > 0 && (now - last_system_activity > IDLE_TIMEOUT_MS)) {
            printf("\n[TIMEOUT] System zawisl. Koncze na sile.\n");
            draw_final_result();
            exit(0);
        }

        // Retransmisja
        for(int i=0; i<registered_count; i++) {
            if(clients[i].pending_job_ack && (now - clients[i].last_job_sent_time > RETRY_TIMEOUT_MS)) {
                send_packet_wrapper(sockfd, &clients[i].last_job_packet, &clients[i]);
                clients[i].last_job_sent_time = now;
            }
        }

        if (activity > 0 && FD_ISSET(sockfd, &readfds)) {
            int n = recvfrom(sockfd, &rx_buffer, sizeof(rx_buffer), 0, (struct sockaddr *)&client_addr, &addr_len);
            if (n < 4 || rx_buffer.header.magic[0] != 'A') continue;

            stats_total_msgs_rcvd++;
            stats_total_bytes_rcvd += n;
            last_system_activity = now;

            int client_id = rx_buffer.header.client_id;
            int type = rx_buffer.header.type;

            if (type == MSG_TYPE_REGISTER) {
                int exists = -1;
                for(int k=0; k<registered_count; k++) {
                    if(clients[k].addr.sin_addr.s_addr == client_addr.sin_addr.s_addr &&
                       clients[k].addr.sin_port == client_addr.sin_port) { exists = k; break; }
                }
                if(exists != -1) {
                    alp_packet_t ack = {0}; ack.header.type = MSG_TYPE_ACK; ack.header.client_id = clients[exists].id;
                    send_packet_wrapper(sockfd, &ack, &clients[exists]);
                } else if (registered_count < MAX_NODES) {
                    clients[registered_count].addr = client_addr;
                    clients[registered_count].addr_len = addr_len;
                    clients[registered_count].id = registered_count + 1;
                    int zone_width = VIRTUAL_W / MAX_NODES; 
                    clients[registered_count].zone_min_x = registered_count * zone_width;
                    clients[registered_count].zone_max_x = (registered_count + 1) * zone_width;
                    printf("[POLACZENIE] Node %d (%d-%d)\n", clients[registered_count].id, clients[registered_count].zone_min_x, clients[registered_count].zone_max_x);
                    alp_packet_t ack = {0}; ack.header.type = MSG_TYPE_ACK; ack.header.client_id = clients[registered_count].id;
                    send_packet_wrapper(sockfd, &ack, &clients[registered_count]);
                    registered_count++;

                    if (registered_count == MAX_NODES && !simulation_started) {
                        simulation_started = 1;
                        active_jobs = 1;
                        last_system_activity = now;
                        printf("\n[START] Start symulacji.\n");
                        usleep(500000); 
                        float startX = (float)(VIRTUAL_W / 2);
                        float startY = (float)(VIRTUAL_H / 2);
                        int startNode = 0;
                        for(int k=0; k<MAX_NODES; k++) {
                            if (startX >= clients[k].zone_min_x && startX < clients[k].zone_max_x) { startNode = k; break; }
                        }
                        printf("[JOB] Start w Node %d (%.1f, %.1f)\n", clients[startNode].id, startX, startY);
                        send_job(sockfd, startNode, startX, startY, 0.0, 0, &config);
                    }
                }
            }
            else {
                int idx = -1;
                for(int i=0; i<registered_count; i++) { if(clients[i].id == client_id) { idx=i; break; } }
                if(idx != -1) {
                    if (clients[idx].pending_job_ack) clients[idx].pending_job_ack = 0;

                    if (type == MSG_TYPE_DATA) {
                        int count = rx_buffer.body.data.count;
                        for(int i=0; i<count; i++) {
                            int16_t x = ntohs(rx_buffer.body.data.coords[i*2]);
                            int16_t y = ntohs(rx_buffer.body.data.coords[i*2+1]);
                            if(x >= 0 && x < VIRTUAL_W && y >= 0 && y < VIRTUAL_H) canvas[y][x] = '#';
                        }
                    }
                    else if (type == MSG_TYPE_HANDOVER) {
                        int32_t ex_raw = ntohl(rx_buffer.body.handover.exit_x);
                        int32_t ey_raw = ntohl(rx_buffer.body.handover.exit_y);
                        int32_t ea_raw = ntohl(rx_buffer.body.handover.exit_angle);
                        uint16_t cidx = ntohs(rx_buffer.body.handover.current_index);
                        float ex = (float)ex_raw / ALP_SCALE;
                        float ey = (float)ey_raw / ALP_SCALE;
                        float ea = (float)ea_raw / ALP_SCALE;
                        
                        printf("[HANDOVER] Node %d skonczyl na X=%.1f -> ", client_id, ex);
                        float vx = cos(ea * M_PI / 180.0);
                        float nudge = (vx >= 0) ? 0.5 : -0.5;
                        float target_x = ex + nudge;

                        int target_node_idx = -1;
                        for(int k=0; k<MAX_NODES; k++) {
                            if (target_x >= clients[k].zone_min_x && target_x < clients[k].zone_max_x) {
                                target_node_idx = k; break;
                            }
                        }
                        
                        if (target_node_idx != -1) {
                             printf("Przekazano do Node %d\n", clients[target_node_idx].id);
                             send_job(sockfd, target_node_idx, ex, ey, ea, cidx, &config);
                        } else {
                             printf("SCIANA/POZA MAPA\n");
                             active_jobs--;
                             if(active_jobs <= 0) { draw_final_result(); exit(0); }
                        }
                    }
                    else if (type == MSG_TYPE_COMPLETE) {
                        active_jobs--; 
                        if(active_jobs <= 0) {
                            draw_final_result();
                            exit(0);
                        }
                    }
                }
            }
        }
    }
    return 0;
}
