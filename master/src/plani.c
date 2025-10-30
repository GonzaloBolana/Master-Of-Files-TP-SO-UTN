#include <../../utils/src/comunicacion.h>
#include <commons/config.h>
extern t_config* config_master;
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
#include <plani.h>


#define IP_WORKER "127.0.0.1"
#define PUERTO_WORKER 9002
#define WORKER_BLOCK_TIME 5
pthread_mutex_t mutex_id = PTHREAD_MUTEX_INITIALIZER;


/*
void inicializar_plani(){
    cola_ready = list_create();
    pthread_mutex_init(&mutex_cola, NULL);
    log_info(logger_master, "Plani inicializado");

}
*/


void agregar_a_ready(query_t* q) {
    pthread_mutex_lock(&mutex_cola);
    list_add(cola_ready, q);
    pthread_mutex_unlock(&mutex_cola);
    sem_post(&sem_queries_ready);
}

query_t* obtener_siguiente_ready() {

    pthread_mutex_lock(&mutex_cola);

    if (list_is_empty(cola_ready)) {
        pthread_mutex_unlock(&mutex_cola);
        return NULL;
    }
    query_t* q = (query_t*)list_remove(cola_ready, 0); ;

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



// Busca un worker libre y despacha la query. Devuelve true si pudo despachar, false si no hay workers libres.
bool despachar_query_a_worker(query_t* q) {
    int idx_worker = -1;
    int worker_fd = -1;
    pthread_mutex_lock(&mutex_workers);
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && !workers[i].ocupado) {
            idx_worker = i;
            worker_fd = workers[i].fd;
            workers[i].ocupado = true;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_workers);
    if (idx_worker == -1) return false;

    log_info(logger_master, "[PLANIFICADOR] Despachando Query %d a Worker %d (FD: %d)", q->id, workers[idx_worker].worker_id, worker_fd);
    t_paquete* paquete_para_worker = crear_paquete(QUERY_INSTRUCCION);
    for (int i = 0; i < list_size(q->instrucciones); i++) {
        char* instruccion = list_get(q->instrucciones, i);
        agregar_a_paquete(paquete_para_worker, instruccion, strlen(instruccion) + 1);
    }
    enviar_paquete(paquete_para_worker, worker_fd);
    eliminar_paquete(paquete_para_worker);
    send(worker_fd, &(q->prioridad), sizeof(int), 0);
    send(worker_fd, &(q->id), sizeof(int), 0);
    struct forward_args* args = malloc(sizeof(struct forward_args));
    args->fd_worker = worker_fd;
    args->fd_query = q->socket_query_ctrl;
    args->id_worker = workers[idx_worker].worker_id;
    args->id_query = q->id;
    args->idx_worker = idx_worker;
    pthread_t thread;
    pthread_create(&thread, NULL, forward_worker_to_query, args);
    pthread_detach(thread);
    q->estado = EXEC;
    return true;
}

//FIFO


void* planificador_fifo(void* _) {
    while (1) {
        sem_wait(&sem_queries_ready);
        query_t* q = obtener_siguiente_ready();
        if (!q) continue;
        while (!despachar_query_a_worker(q)) {
            usleep(10000); // Espera breve si no hay worker libre
        }
    }
    return NULL;
}

// --- PRIORIDADES CON DESALOJO Y AGING ---
// Aging: reduce la prioridad (mejora) de las queries en READY cada intervalo
void* aging_thread(void* _) {
    int tiempo_aging = config_get_int_value(config_master, "TIEMPO_AGING");
    if (tiempo_aging <= 0) return NULL;
    while (1) {
        usleep(tiempo_aging * 1000);
        pthread_mutex_lock(&mutex_cola);
        for (int i = 0; i < list_size(cola_ready); i++) {
            query_t* q = list_get(cola_ready, i);
            if (q->prioridad > 0) {
                int old = q->prioridad;
                q->prioridad--;
                log_info(logger_master, "##%d Cambio de prioridad: %d - %d", q->id, old, q->prioridad);
            }
        }
        pthread_mutex_unlock(&mutex_cola);
    }
    return NULL;
}

// Devuelve la query de mayor prioridad (menor valor) de la cola READY
query_t* obtener_siguiente_ready_prioridad() {
    pthread_mutex_lock(&mutex_cola);
    if (list_is_empty(cola_ready)) {
        pthread_mutex_unlock(&mutex_cola);
        return NULL;
    }
    int idx = 0;
    int mejor = ((query_t*)list_get(cola_ready, 0))->prioridad;
    for (int i = 1; i < list_size(cola_ready); i++) {
        query_t* q = list_get(cola_ready, i);
        if (q->prioridad < mejor) {
            mejor = q->prioridad;
            idx = i;
        }
    }
    query_t* q = list_remove(cola_ready, idx);
    pthread_mutex_unlock(&mutex_cola);
    return q;
}

void* planificador_prioridades_aging(void* _) {
    // Lanzar hilo de aging
    pthread_t hilo_aging;
    pthread_create(&hilo_aging, NULL, aging_thread, NULL);
    pthread_detach(hilo_aging);
    while (1) {
        sem_wait(&sem_queries_ready);
        query_t* q = obtener_siguiente_ready_prioridad();
        if (!q) continue;
        while (!despachar_query_a_worker(q)) {
            // Desalojo: Si hay una query en ejecución con menor prioridad, desalojar
            // (TO DO: Implementar lógica de desalojo real)
            usleep(10000);
        }
    }
    return NULL;
}

void simular_llegada_queries() {
    for (int i = 0; i < 5; i++) {
        query_t* q = malloc(sizeof(query_t));
        q->id = asignar_id();
        snprintf(q->nombre, sizeof(q->nombre), "Query_%d", q->id);
        
        // CORRECCIÓN 1: Inicializar la lista de instrucciones (Obligatorio)
        q->instrucciones = list_create(); 
        
        // CORRECCIÓN 2: Llenar la lista con instrucciones de prueba (simulación)
        // Usamos strdup para duplicar el string y que list_add almacene un puntero válido.
        list_add(q->instrucciones, strdup("READ tabla1")); 
        list_add(q->instrucciones, strdup("WRITE dato2"));
        // El contenido original (simulado) ahora es irrelevante, pero se mantiene:
        snprintf(q->contenido, sizeof(q->contenido), "Total_Instrucciones: %d", list_size(q->instrucciones));

        q->estado = READY;
        q->socket_query_ctrl = -1;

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

