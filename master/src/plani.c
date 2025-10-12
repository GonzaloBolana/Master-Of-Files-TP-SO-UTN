/*
ESTADOS:READY->EXE->EXIT/TERMINADO
ALGORITMOS:FIFO & SJF con desalojo, prioridad y aging (NO HRRN)
*/
#include <stdio.h>
#include <commons/collections/list.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <stdbool.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <arpa/inet.h>



typedef enum {
    READY,
    EXEC,
    EXIT
} estado_query_t;

typedef struct {
    int id;
    char nombre[50];
    t_list instrucciones;
    char contenido[256];     // lo que contiene la query (ruta de archivo, etc.)
    int socket_query_ctrl;   // socket con el cliente Query Control
    estado_query_t estado;
} query_t;


#define IP_WORKER "127.0.0.1"
#define PUERTO_WORKER 9002

extern pthread_mutex_t mutex_cola = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_id = PTHREAD_MUTEX_INITIALIZER;
extern sem_t sem_queries_ready;

extern query_t* cola_ready[100];
int cantidad_ready = 0;

bool worker_libre = true;
int next_query_id = 0;


void agregar_a_ready(query_t* q) {
    pthread_mutex_lock(&mutex_cola);
    cola_ready[cantidad_ready++] = q;
    pthread_mutex_unlock(&mutex_cola);
    sem_post(&sem_queries_ready);
}

query_t* obtener_siguiente_ready() {
    pthread_mutex_lock(&mutex_cola);
    if (cantidad_ready == 0) {
        pthread_mutex_unlock(&mutex_cola);
        return NULL;
    }
    query_t* q = cola_ready[0];
    for (int i = 1; i < cantidad_ready; i++)
        cola_ready[i - 1] = cola_ready[i];
    cantidad_ready--;
    pthread_mutex_unlock(&mutex_cola);
    return q;
}

int asignar_id() {
    pthread_mutex_lock(&mutex_id);
    int id = next_query_id++;
    pthread_mutex_unlock(&mutex_id);
    return id;
}

//Comunicación con Worker

int conectar_con_worker() {
    int socket_worker;
    struct sockaddr_in dir_worker;

    socket_worker = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_worker == -1) {
        perror("Error al crear socket del Worker");
        return -1;
    }

    dir_worker.sin_family = AF_INET;
    dir_worker.sin_port = htons(PUERTO_WORKER);
    inet_pton(AF_INET, IP_WORKER, &dir_worker.sin_addr);

    if (connect(socket_worker, (struct sockaddr*)&dir_worker, sizeof(dir_worker)) < 0) {
        perror("Error al conectar con Worker");
        close(socket_worker);
        return -1;
    }

    return socket_worker;
}

void enviar_query_a_worker(query_t* q) {
    int socket_worker = conectar_con_worker();
    if (socket_worker == -1) return;

    printf("[MASTER] Enviando Query ID=%d al Worker...\n", q->id);

    // Enviamos el ID y contenido
    send(socket_worker, &q->id, sizeof(int), 0);
    send(socket_worker, q->contenido, sizeof(q->contenido), 0);

    // Esperamos respuesta del Worker (simulada)
    char buffer[256];
    int bytes = recv(socket_worker, buffer, sizeof(buffer) - 1, 0);
    if (bytes > 0) {
        buffer[bytes] = '\0';
        printf("[MASTER] Worker devolvió resultado: %s\n", buffer);

        // Reenviar el resultado al Query Control
        send(q->socket_query_ctrl, buffer, strlen(buffer) + 1, 0);
    }

    close(socket_worker);
}

//FIFO

void* planificador_fifo(void* _) {
    while (1) {
        sem_wait(&sem_queries_ready);

        if (worker_libre) {
            worker_libre = false;

            query_t* q = obtener_siguiente_ready();
            if (q == NULL)
                continue;

            printf("[PLANIFICADOR] Query %d pasa de READY a EXEC\n", q->id);
            q->estado = EXEC;

            enviar_query_a_worker(q);

            printf("[PLANIFICADOR] Query %d pasó a EXIT\n", q->id);
            q->estado = EXIT;

            worker_libre = true;
        } else {
            sleep(1);
        }
    }
    return NULL;
}

void simular_llegada_queries() {
    for (int i = 0; i < 5; i++) {
        query_t* q = malloc(sizeof(query_t));
        q->id = asignar_id();
        snprintf(q->nombre, sizeof(q->nombre), "Query_%d", q->id);
        snprintf(q->contenido, sizeof(q->contenido), "SELECT * FROM tabla_%d;", q->id);
        q->estado = READY;
        q->socket_query_ctrl = -1; // en real, sería el socket de conexión con Query Control

        printf("[MASTER] Recibida %s (ID=%d) → estado READY\n", q->nombre, q->id);
        agregar_a_ready(q);

        sleep(1);
    }
}

//Al main de master
    // sem_init(&sem_queries_ready, 0, 0);

    // pthread_t hilo_planificador;
    // pthread_create(&hilo_planificador, NULL, planificador_fifo, NULL);

    // // En un entorno real, esto sería el servidor que recibe las Queries
    // simular_llegada_queries();

    // pthread_join(hilo_planificador, NULL);
    // sem_destroy(&sem_queries_ready);
    // return 0;

