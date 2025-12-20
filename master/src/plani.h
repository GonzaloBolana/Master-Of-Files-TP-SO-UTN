#ifndef PLANI_H
#define PLANI_H

#include <../../utils/src/comunicacion.h>
#include <commons/collections/list.h>
#include <pthread.h>
#include <stdbool.h>
#include <commons/log.h>
#include <commons/config.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#define MAX_WORKERS 32

typedef enum {
    READY,
    EXEC,
    EXIT
} estado_query_t;

typedef struct {
    int id;
    char nombre[50];
    t_list* instrucciones;
    char contenido[256];     // lo que contiene la query (ruta de archivo, etc.)
    int socket_query_ctrl;   // socket con el cliente Query Control
    short prioridad;
    int pc;
    estado_query_t estado;
} query_t;
typedef struct {
    int fd;
    int worker_id;
    bool ocupado;
    query_t* query_asignada;
} t_worker_entry;

typedef struct forward_args {
    int fd_worker;
    int fd_query;
    int id_worker;
    int id_query;
    int idx_worker;
    query_t* query;
} forward_args;

extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_cola;
extern sem_t sem_queries_ready;
extern sem_t sem_workers_libres;
extern t_list* cola_ready;
extern int tiempo_aging;  
extern char* algoritmo_planificacion;
extern int next_query_id;    
extern t_worker_entry workers[MAX_WORKERS];
extern int workers_count;
extern t_log* logger_master;

void* forward_worker_to_query(void* arg); 
int asignar_id();
void* planificador_fifo(void* _);
void* planificador_prioridades_aging(void* _);
void inicializar_plani();
void agregar_a_ready(query_t* q);
void hilo_planificador();

int buscar_victima_para_desalojo(int prioridad_nueva);
void desalojar_worker(int idx_victima,int motivo);

#endif
