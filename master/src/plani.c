#include "plani.h"
#define MOTIVO_DESCONEXION 0
#define MOTIVO_PRIORIDAD 1
extern int workers_count;
pthread_mutex_t mutex_id = PTHREAD_MUTEX_INITIALIZER;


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


void despachar_query_a_worker(query_t* q) {
    pthread_mutex_lock(&mutex_workers);

    int idx_worker = -1;

    // Bucle para encontrar un worker libre y VIVO
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && !workers[i].ocupado) {
            t_paquete* paquete_para_worker = crear_paquete(QUERY_INSTRUCCION);
            for (int j = 0; j < list_size(q->instrucciones); j++) {
                char* instruccion = list_get(q->instrucciones, j);
                agregar_a_paquete(paquete_para_worker, instruccion, strlen(instruccion) + 1);
            }
            if (enviar_paquete(paquete_para_worker, workers[i].fd) == -1) {

                log_info(logger_master, "## Se desconecta el Worker %d - Se finaliza la Query %d - Cantidad total de Workers: %d", 
                         workers[i].worker_id, q->id, workers_count - 1);
                
                // Limpiamos al worker muerto
                close(workers[i].fd);
                workers[i].fd = -1;
                workers[i].worker_id = -1;
                workers[i].ocupado = false;
                workers_count--; 
                
                eliminar_paquete(paquete_para_worker);
                
                continue; 
            }
            
            eliminar_paquete(paquete_para_worker);

            // Mandamos el resto de los datos
            send(workers[i].fd, &(q->prioridad), sizeof(int), 0);
            send(workers[i].fd, &(q->id), sizeof(int), 0);
            send(workers[i].fd, &(q->pc), sizeof(int), 0);

            // Asignamos lógicamente
            idx_worker = i;
            workers[i].ocupado = true;
            workers[i].query_asignada = q;

            log_info(logger_master, "[PLANIFICADOR] Despachando Query %d a Worker %d (FD: %d)", q->id, workers[i].worker_id, workers[i].fd);
            
            // LOG OBLIGATORIO
            log_info(logger_master, "## Se envía la Query %d (%d) al Worker %d", q->id, q->prioridad, workers[i].worker_id);

            // Lanzamos el hilo que espera al worker
            struct forward_args* args = malloc(sizeof(struct forward_args));
            args->fd_worker = workers[i].fd;
            args->fd_query = q->socket_query_ctrl;
            args->id_worker = workers[i].worker_id;
            args->id_query = q->id;
            args->idx_worker = i;
            args->query = q;

            pthread_t thread;
            pthread_create(&thread, NULL, forward_worker_to_query, args);
            pthread_detach(thread);
            q->estado = EXEC;

            break;
        }
    }

    if (idx_worker == -1) {
        log_warning(logger_master, "No se pudo despachar Query %d (Todos los workers libres fallaron). Volviendo a READY.", q->id);
        
        // Devolvemos la query al principio de READY para no perder su turno
        pthread_mutex_lock(&mutex_cola);
        list_add_in_index(cola_ready, 0, q);
        pthread_mutex_unlock(&mutex_cola);
        sem_post(&sem_queries_ready);
    }

    pthread_mutex_unlock(&mutex_workers);
}

void* planificador_fifo(void* _) {
    while (1) {
        sem_wait(&sem_queries_ready); 
        sem_wait(&sem_workers_libres);

        query_t* q = obtener_siguiente_ready();
        if (!q) {
            log_warning(logger_master, "[FIFO] Se despertó por query pero la cola está vacía.");
            sem_post(&sem_workers_libres);
            continue;
        }

        despachar_query_a_worker(q);
    }
    return NULL;
}

void* aging_thread(void* _) {
   
    if (tiempo_aging <= 0) {
        log_warning(logger_master, "Tiempo de AGING es 0 o menor. Hilo terminado.");
        return NULL;
    }
    while (1) {
        usleep(tiempo_aging * 1000);
        pthread_mutex_lock(&mutex_workers);
        pthread_mutex_lock(&mutex_cola);
        query_t* mejor_ready = NULL;

        if (!list_is_empty(cola_ready)) {
            for (int i = 0; i < MAX_WORKERS; i++) {
                if (workers[i].ocupado && workers[i].query_asignada != NULL) {
                    int prio_running = workers[i].query_asignada->prioridad;
                    int prio_ready = mejor_ready->prioridad;

                    if (prio_ready < prio_running) {
                        log_info(logger_master, "[AGING] Interrupción: Query en Ready %d (Prio %d) gana a Worker %d (Prio %d).", 
                                 mejor_ready->id, prio_ready, workers[i].worker_id, prio_running);
                        
                        int fd_victima = workers[i].fd;
                        int w_id = workers[i].worker_id;
                        int q_id = workers[i].query_asignada->id;
                        int q_prio = workers[i].query_asignada->prioridad;

                        workers[i].query_asignada = NULL;

        log_info(logger_master, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: PRIORIDAD", 
                                 q_id, q_prio, w_id);
                    
                        op_code op = MASTER_DESALOJAR;
                        send(fd_victima, &op, sizeof(op_code), 0);
                    }
                }
            }
            
for (int i = 0; i < list_size(cola_ready); i++) {
                query_t* q = list_get(cola_ready, i);
                // Bajamos prioridad (mejoramos)
                if (q->prioridad > 0) {
                    int prio_anterior = q->prioridad;
                    q->prioridad--;
                    log_info(logger_master, "##Query %d Cambio de prioridad: %d - %d", q->id, prio_anterior, q->prioridad);
                }
                // Buscamos quién quedó con la mejor prioridad (menor número) en toda la lista
                if (mejor_ready == NULL || q->prioridad < mejor_ready->prioridad) {
                    mejor_ready = q;
                }
            }
        }

    if (mejor_ready != NULL) {
            for (int i = 0; i < MAX_WORKERS; i++) {
                if (workers[i].ocupado && workers[i].query_asignada != NULL) {
                    int prio_running = workers[i].query_asignada->prioridad;
                    int prio_ready = mejor_ready->prioridad;

                    if (prio_ready < prio_running) {
                        log_info(logger_master, "[AGING] Interrupción: Query en Ready %d (Prio %d) gana a Worker %d (Prio %d).", 
                                 mejor_ready->id, prio_ready, workers[i].worker_id, prio_running);

                        int fd_victima = workers[i].fd;
                        int w_id = workers[i].worker_id;
                        int q_id = workers[i].query_asignada->id;
                        int q_prio = workers[i].query_asignada->prioridad;

                        workers[i].query_asignada = NULL;

                        log_info(logger_master, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: PRIORIDAD", 
                                 q_id, q_prio, w_id);
                    
                        op_code op = MASTER_DESALOJAR;
                        send(fd_victima, &op, sizeof(op_code), 0);
                    }
                }
            }
        }

        pthread_mutex_unlock(&mutex_cola);
        pthread_mutex_unlock(&mutex_workers);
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
        
        query_t* q_nueva = obtener_siguiente_ready_prioridad();

        if (sem_trywait(&sem_workers_libres) == 0) {
            log_info(logger_master, "[PRIORIDADES] Worker libre encontrado. Despachando Query %d.", q_nueva->id);
            despachar_query_a_worker(q_nueva);
            continue;
        }

        int idx_victima = buscar_victima_para_desalojo(q_nueva->prioridad);
        if (idx_victima == -1) {

            log_info(logger_master, "[PRIORIDADES] Workers ocupados, sin víctima. Query %d vuelve a READY.", q_nueva->id);

            pthread_mutex_lock(&mutex_cola);
            list_add_in_index(cola_ready, 0, q_nueva);
            pthread_mutex_unlock(&mutex_cola);
            
            sem_post(&sem_queries_ready); 
            
            // Esperamos un tiempo antes de volver a intentar
            usleep(500000); // 0.5 segundos
            continue;
        }
        
        desalojar_worker(idx_victima, MOTIVO_PRIORIDAD);

        sem_wait(&sem_workers_libres); 
        
        despachar_query_a_worker(q_nueva);
    }
    return NULL;
}

int buscar_victima_para_desalojo(int prioridad_nueva) {
    int idx_victima = -1;
    int peor_prioridad = prioridad_nueva;

    pthread_mutex_lock(&mutex_workers);
    for (int i = 0; i < MAX_WORKERS; i++) {
        // Buscamos un worker ocupado que SÍ tenga una query asignada
        if (workers[i].ocupado && workers[i].query_asignada != NULL) {
            
            // Comparamos prioridades (menor número = más prioridad)
            if (workers[i].query_asignada->prioridad > peor_prioridad) {
                peor_prioridad = workers[i].query_asignada->prioridad;
                idx_victima = i;
            }
        }
    }
    pthread_mutex_unlock(&mutex_workers);
    
    return idx_victima; // Devuelve -1 si no encontró a nadie peor
}

void desalojar_worker(int idx_victima, int motivo) {
    pthread_mutex_lock(&mutex_workers);
    int fd_victima = workers[idx_victima].fd;
    int worker_id = workers[idx_victima].worker_id;

    int query_id = -1; 
    int query_prio = -1;

    if (workers[idx_victima].query_asignada != NULL) {
        query_id = workers[idx_victima].query_asignada->id;
        query_prio = workers[idx_victima].query_asignada->prioridad;
        // Marcamos null para que el planificador sepa que ya no "cuenta"
        workers[idx_victima].query_asignada = NULL; 
    }
    
    pthread_mutex_unlock(&mutex_workers);

    char* motivo_str = (motivo == MOTIVO_PRIORIDAD) ? "PRIORIDAD" : "DESCONEXION";

    log_info(logger_master, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: %s", query_id, query_prio, worker_id, motivo_str);
    
    op_code op = MASTER_DESALOJAR; 
    send(fd_victima, &op, sizeof(op_code), 0);
}
