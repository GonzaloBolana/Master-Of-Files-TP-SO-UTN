#ifndef PLANI_H
#define PLANI_H

#include <commons/collections/list.h>
#include <pthread.h>
#include <stdbool.h>
#include <commons/log.h>
#include <../../utils/src/comunicacion.h>
#include <semaphore.h>

#define MAX_WORKERS 32

typedef struct {
    int fd;
    int worker_id;
    bool ocupado;
    time_t last_query_end_time; // timestamp de fin de última query
} t_worker_entry;

typedef struct forward_args {
    int fd_worker;
    int fd_query;
    int id_worker;
    int id_query;
    int idx_worker; // para acceder rápido al worker
} forward_args;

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
    estado_query_t estado;
} query_t;



extern t_log* logger_master;
extern t_worker_entry workers[MAX_WORKERS];

extern pthread_mutex_t mutex_workers;

extern pthread_mutex_t mutex_cola;

extern sem_t sem_queries_ready;

extern sem_t sem_workers_libres;

extern t_list* cola_ready;

//int cantidad_ready = 0; No lo necesitamos t_list de comunicacion gestiona el tamaño dinamicamente.
 
extern bool worker_libre;
extern int next_query_id;

void* forward_worker_to_query(void* arg); 
void* planificador_fifo(void* _);
void* planificador_prioridades_aging(void* _);
void inicializar_plani();
void agregar_a_ready(query_t* q);
void hilo_planificador();

#endif