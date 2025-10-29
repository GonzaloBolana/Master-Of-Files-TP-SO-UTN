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
    list_add(cola_ready,q);
    //cola_ready[cantidad_ready++] = q;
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


void despachar_query_a_worker(query_t* q) {
    int idx_worker = -1;
    int worker_fd = -1;
    time_t now = time(NULL);
    int min_wait = WORKER_BLOCK_TIME; // tiempo mínimo a esperar si todos están bloqueados
    bool found = false;

    pthread_mutex_lock(&mutex_workers);
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && workers[i].ocupado == false) {
            // Chequear si el worker está bloqueado por tiempo
            if (workers[i].last_query_end_time != 0) {
                int wait = WORKER_BLOCK_TIME - (now - workers[i].last_query_end_time);
                if (wait > 0) {
                    if (wait < min_wait) min_wait = wait;
                    continue; // Saltar este worker, sigue bloqueado
                }
            }
            idx_worker = i;
            worker_fd = workers[i].fd;
            workers[i].ocupado = true;
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_workers);

    while (!found) {
        // No hay worker disponible (todos ocupados o bloqueados)
        log_warning(logger_master, "[PLANIFICADOR] No se encontró Worker libre/desbloqueado. Esperando %d segundos para Query %d...", min_wait, q->id);
        sleep(min_wait);
        // Recalcular disponibilidad
        now = time(NULL);
        min_wait = WORKER_BLOCK_TIME;
        pthread_mutex_lock(&mutex_workers);
        for (int i = 0; i < MAX_WORKERS; i++) {
            if (workers[i].fd != -1 && workers[i].ocupado == false) {
                if (workers[i].last_query_end_time != 0) {
                    int wait = WORKER_BLOCK_TIME - (now - workers[i].last_query_end_time);
                    if (wait > 0) {
                        if (wait < min_wait) min_wait = wait;
                        continue;
                    }
                }
                idx_worker = i;
                worker_fd = workers[i].fd;
                workers[i].ocupado = true;
                found = true;
                break;
            }
        }
        pthread_mutex_unlock(&mutex_workers);
    }

    // 2. Despachar la Query (usa la comunicación existente)
    log_info(logger_master, "[PLANIFICADOR] Despachando Query %d a Worker %d (FD: %d)", 
             q->id, workers[idx_worker].worker_id, worker_fd);
    
    // Aquí deberías enviar las instrucciones reales, no solo id y contenido simulado
    // Por simplicidad, adaptamos la función que tenías:

    // Crear y enviar paquete de instrucciones (adaptado de tu master.c):
    t_paquete* paquete_para_worker = crear_paquete(QUERY_INSTRUCCION);
    // Necesitas enviar los strings de las instrucciones de q->instrucciones
    // Como q->instrucciones es un t_list, el loop debe ser:
    for (int i = 0; i < list_size(q->instrucciones); i++) {
        char* instruccion = list_get(q->instrucciones, i);
        agregar_a_paquete(paquete_para_worker, instruccion, strlen(instruccion) + 1);
    }
    enviar_paquete(paquete_para_worker, worker_fd);
    eliminar_paquete(paquete_para_worker);

    send(worker_fd, &(q->prioridad), sizeof(int), 0);
    send(worker_fd, &(q->id), sizeof(int), 0);
    // 3. Crear hilo para esperar la finalización de la Query (Esto libera al planificador)
    struct forward_args* args = malloc(sizeof(struct forward_args));
    args->fd_worker = worker_fd;
    args->fd_query = q->socket_query_ctrl; // socket del cliente original
    args->id_worker = workers[idx_worker].worker_id;
    args->id_query = q->id;
        args->idx_worker = idx_worker; // Add idx_worker to args

    pthread_t thread;
    // La función 'forward_worker_to_query' debe encargarse de MARCAR el worker como LIBRE al terminar.
    pthread_create(&thread, NULL, forward_worker_to_query, args);
    pthread_detach(thread);
    
    // 4. Marcar la Query como EXEC
    q->estado = EXEC; 
}

//FIFO

void* planificador_fifo(void* _) {
    while (1) {
        // Espera a que haya QUERIES en la cola READY y un worker libre
        sem_wait(&sem_queries_ready);

        sem_wait(&sem_workers_libres);

        query_t* q = obtener_siguiente_ready();

        if (q == NULL) {
            // Error de lógica, pero por si acaso...
            log_warning(logger_master, "[PLANIFICADOR] Se despertó por query, pero la cola está vacía.");
            // Devolvemos el "ticket" del worker que no usamos
            sem_post(&sem_workers_libres); 
            continue;
        }
        // 3. Despacha la Query (ahora SÍ encontrará un worker)
        despachar_query_a_worker(q);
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

