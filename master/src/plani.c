#include <../../utils/src/comunicacion.h>
#include <commons/config.h>
extern t_config* config_master;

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


extern int workers_count;
pthread_mutex_t mutex_id = PTHREAD_MUTEX_INITIALIZER;
int tiempo_aging = 0;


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


// Busca un worker libre y despacha la query. Como los planificadores ya identifican si hay un worker libre, no necesitamos retornar un bool.
void despachar_query_a_worker(query_t* q) {
    pthread_mutex_lock(&mutex_workers);

    int idx_worker = -1;

    // Bucle para encontrar un worker libre y VIVO
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && !workers[i].ocupado) {
            
            // Encontré uno libre. Preparamos el paquete.
            t_paquete* paquete_para_worker = crear_paquete(QUERY_INSTRUCCION);
            for (int j = 0; j < list_size(q->instrucciones); j++) {
                char* instruccion = list_get(q->instrucciones, j);
                agregar_a_paquete(paquete_para_worker, instruccion, strlen(instruccion) + 1);
            }

            // --- ACÁ ESTÁ EL CAMBIO CLAVE ---
            // Intentamos enviar. Si devuelve -1, el worker está muerto.
            if (enviar_paquete(paquete_para_worker, workers[i].fd) == -1) {
                log_error(logger_master, "## Detección de error: Worker %d desconectado al intentar despachar.", workers[i].worker_id);
                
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
        // Si salimos del for y idx_worker sigue siendo -1, fallaron todos los libres.
        log_warning(logger_master, "No se pudo despachar Query %d (Todos los workers libres fallaron). Volviendo a READY.", q->id);
        
        // Devolvemos la query al principio de READY para no perder su turno
        pthread_mutex_lock(&mutex_cola);
        list_add_in_index(cola_ready, 0, q);
        pthread_mutex_unlock(&mutex_cola);
        sem_post(&sem_queries_ready);
    }

    pthread_mutex_unlock(&mutex_workers);
}
/*
void despachar_query_a_worker(query_t* q) {
    pthread_mutex_lock(&mutex_workers);
    int idx_worker = -1;
    
    //Ahora podemos ENCUENTRAR, OCUPAR y ASIGNAR
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && !workers[i].ocupado) {
            idx_worker = i;
            worker_fd = workers[i].fd;
            workers[i].ocupado = true;
            workers[i].query_asignada = q;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_workers);

    if (idx_worker == -1)
    {
    log_error(logger_master, "[PLANIF] ¡ERROR! Se consumió semáforo de worker, pero no se encontró ninguno libre.");
    agregar_a_ready(q); 
    sem_post(&sem_workers_libres);
    return;  
    }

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
    send(worker_fd, &(q->pc), sizeof(int), 0);

    struct forward_args* args = malloc(sizeof(struct forward_args));
    args->fd_worker = worker_fd;
    args->fd_query = q->socket_query_ctrl;
    args->id_worker = workers[idx_worker].worker_id;
    args->id_query = q->id;
    args->idx_worker = idx_worker;
    args->query = q;

    pthread_t thread;
    pthread_create(&thread, NULL, forward_worker_to_query, args);
    pthread_detach(thread);
    q->estado = EXEC;
}
*/
//FIFO

void* planificador_fifo(void* _) {
    while (1) {
        sem_wait(&sem_queries_ready); 
        sem_wait(&sem_workers_libres);

        //Tenemos que esperar workers y queries libres.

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

// --- PRIORIDADES CON DESALOJO Y AGING ---
// Aging: reduce la prioridad (mejora) de las queries en READY cada intervalo
void* aging_thread(void* _) {
   
    if (tiempo_aging <= 0) {
        log_warning(logger_master, "Tiempo de AGING es 0 o menor. Hilo terminado.");
        return NULL;
    }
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

//PRIORIDADES 
void* planificador_prioridades_aging(void* _) {
    // Lanzar hilo de aging
    pthread_t hilo_aging;
    pthread_create(&hilo_aging, NULL, aging_thread, NULL);
    pthread_detach(hilo_aging);

    while (1) {
        sem_wait(&sem_queries_ready);
        
        //Sacamos la query más prioritaria de READY
        query_t* q_nueva = obtener_siguiente_ready_prioridad();

        //Hacemos el intento de tomar un worker libre (SIN BLOQUEARNOS)
        if (sem_trywait(&sem_workers_libres) == 0) {
            // ¡Genial! Había un worker libre. Despachamos.
            log_info(logger_master, "[PRIORIDADES] Worker libre encontrado. Despachando Query %d.", q_nueva->id);
            despachar_query_a_worker(q_nueva);
            continue;
        }

        // Si no hay workers libres tenemos que elegir una victima para el desalojo.
        int idx_victima = buscar_victima_para_desalojo(q_nueva->prioridad);
        if (idx_victima == -1) {
            // La query nueva no es lo suficientemente prioritaria.
            log_info(logger_master, "[PRIORIDADES] Workers ocupados, sin víctima. Query %d vuelve a READY.", q_nueva->id);
            // La devolvemos al principio de la cola (o usamos agregar_a_ready)
            pthread_mutex_lock(&mutex_cola);
            list_add_in_index(cola_ready, 0, q_nueva);
            pthread_mutex_unlock(&mutex_cola);
            
            // IMPORTANTE: Como la devolvimos, hacemos post para que el semáforo no quede en 0
            sem_post(&sem_queries_ready); 
            
            // Esperamos un tiempo antes de volver a intentar
            usleep(500000); // 0.5 segundos
            continue;
        }

        log_info(logger_master, "[PRIORIDADES] ¡Desalojo! Query %d (Prio %d) desaloja a Worker %d.", q_nueva->id, q_nueva->prioridad, workers[idx_victima].worker_id);
        
        //Mandamos la señal de desalojo al worker víctima
        desalojar_worker(idx_victima);

        //Esperamos (bloqueados) a que ese worker víctima TERMINE y libere el semáforo
        //(El 'forward_worker_to_query' de la víctima hará el sem_post)
        sem_wait(&sem_workers_libres); 
        
        //Despachamos la nueva query prioritaria
        despachar_query_a_worker(q_nueva);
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
//Buscamos un worker ocupado que tenga una query de PEOR prioridad que la nueva.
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

// Envía la señal de desalojo al Worker
void desalojar_worker(int idx_victima) {
    pthread_mutex_lock(&mutex_workers);
    int fd_victima = workers[idx_victima].fd;
    int worker_id = workers[idx_victima].worker_id;
    int query_id = workers[idx_victima].query_asignada->id;
    int query_prio = workers[idx_victima].query_asignada->prioridad;
    
    // IMPORTANTE: Marcamos al worker como "lógicamente ocupado" 
    // pero "sin query". El 'forward_worker_to_query' lo liberará.
    workers[idx_victima].query_asignada = NULL; 
    
    pthread_mutex_unlock(&mutex_workers);

    log_info(logger_master, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: PRIORIDAD", query_id, query_prio, worker_id);
    
    // Enviamos el OP_CODE de desalojo
    // (Asumimos op_code 6 = MASTER_DESALOJAR)
    op_code op = MASTER_DESALOJAR; 
    send(fd_victima, &op, sizeof(op_code), 0);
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

