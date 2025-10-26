#include <../../utils/src/comunicacion.h>
#include <pthread.h>
#include <semaphore.h>
#include <plani.h>


t_log* logger_master; //Chequear bien el tema de los extenr logger y config. Porque globalmente no me funciono con logger y config.
t_config* config_master;
void worker_conexion(int cliente_fd);
void query_conexion(int cliente_fd);
void* forward_worker_to_query(void* arg);


pthread_mutex_t mutex_workers = PTHREAD_MUTEX_INITIALIZER; 
bool worker_libre = true; // Aunque worker_libre se recomienda eliminar
int next_query_id = 0;


t_worker_entry workers[MAX_WORKERS];
int workers_count = 0;
static int query_id_global = 0; // contador de querys
pthread_mutex_t mutex_cola = PTHREAD_MUTEX_INITIALIZER;
sem_t sem_queries_ready;
sem_t sem_workers_libres;
t_list* cola_ready; // En plani.h esta definida como extern query_t* cola_ready[100], esta repitiendo variable

#include <time.h>
#define WORKER_BLOCK_TIME 5 // segundos

int main()
{
    // inicializar tabla workers
    for (int i = 0; i < MAX_WORKERS; i++) { workers[i].fd = -1; workers[i].worker_id = -1; workers[i].ocupado = false; }
    logger_master = iniciar_logger("Master.log", "MASTER-LOG", 1, LOG_LEVEL_INFO);
    log_info(logger_master, "MASTER-LOG Inicializado");
    config_master = iniciar_config("cliente-master.config");

    char* puerto_escucha = config_get_string_value(config_master, "PUERTO_ESCUCHA");
    //char* algoritmo_planificacion = config_get_string_value(config_master, "ALGORITMO_PLANIFICACION");
    //char* tiempo_aging = config_get_string_value(config_master, "TIEMPO_AGING");
   
    int server_master = iniciar_servidor(puerto_escucha, logger_master);
    if(server_master != -1)
    {
        log_info(logger_master,"Esperando a que se conecten clientes...");
        //esperar_cliente(server_master, logger_master);
    }
    //iniciar cola READY
      cola_ready=list_create();
if(sem_init(&sem_queries_ready, 0,0) !=0){
    log_error(logger_master, "Error inicializando semáforo del planificador");
    exit(EXIT_FAILURE);
}
if(sem_init(&sem_workers_libres, 0, 0) != 0) { 
    log_error(logger_master, "Error inicializando semáforo de workers");
    exit(EXIT_FAILURE);
}
pthread_t hilo_plani;
if (pthread_create(&hilo_plani, NULL, planificador_fifo, NULL) != 0) {
    log_error(logger_master, "Error creando hilo planificador");
    exit(EXIT_FAILURE);}
    pthread_detach(hilo_plani);


    //WHILE PRICIPAL
    while (1)
    {
        int cliente_fd = esperar_cliente(server_master, logger_master);
        if (cliente_fd == -1) {
            log_error(logger_master, "ERROR al aceptar al cliente");
            continue;
        }

        int tipo = 0;
        if (recv(cliente_fd, &tipo, sizeof(int), MSG_WAITALL) <= 0) {
            log_error(logger_master, "No se pudo recibir 'tipo' desde el cliente");
            close(cliente_fd);
            continue;
        }

        switch (tipo) {
            case 1:
                worker_conexion(cliente_fd);
                break;
            case 2:
                query_conexion(cliente_fd);
                break;
            default:
                log_error(logger_master, "Tipo de mensaje desconocido: %d", tipo);
                close(cliente_fd);
                break;
        }
    }

    terminar_programa(server_master, logger_master, config_master);

}

void worker_conexion(int cliente_fd){
    int worker_id;
    recv(cliente_fd, &worker_id, sizeof(int), MSG_WAITALL);
    log_info(logger_master, "Conectado al worker %d", worker_id);

    int pos = -1;
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd == cliente_fd || workers[i].fd == -1) {pos = i; break;}
    }

    if (pos != -1) {
        workers[pos].fd = cliente_fd;
        workers[pos].worker_id = worker_id;
        workers[pos].ocupado = false;
        workers[pos].last_query_end_time = 0;
        workers_count++;
        log_info(logger_master, "## Se conecta el Worker %d - Cantidad total de Workers: %d", worker_id, workers_count);
        sem_post(&sem_workers_libres);
    }
}

void query_conexion(int cliente_fd){
    //separar funciones
   // char path_query[256] = {0}; // inicialización en 0
    int prioridad;

    //recv(cliente_fd, path_query, sizeof(path_query), MSG_WAITALL);
    //recv(cliente_fd, &prioridad, sizeof(int), MSG_WAITALL);
    if (recv(cliente_fd, &prioridad, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger_master, "No se pudo recibir la prioridad de la Query.");
        close(cliente_fd);
        return;
    }

    op_code codigo = recibir_operacion(cliente_fd);
    if (codigo != QUERY_INSTRUCCION) {
        log_error(logger_master, "Se esperaba un paquete de instrucciones de Query, pero se recibió el código: %d", codigo);
        close(cliente_fd);
        return;
    }

    t_list* instrucciones = recibir_paquete(cliente_fd);
    if (instrucciones == NULL || list_is_empty(instrucciones)) {
        log_error(logger_master, "El paquete de instrucciones de la Query está vacío o es inválido.");
        close(cliente_fd);
        return;
    }


    int query_id = query_id_global++;

    log_info(logger_master,
    "## Se conectó un Query Control para ejecutar la Query %d con prioridad %d - Id asignado: %d.",
    list_size(instrucciones), prioridad, query_id);


    query_t* nueva_query = malloc(sizeof(query_t));
    if (nueva_query == NULL) {
        log_error(logger_master, "Error al alocar memoria para nueva query. Query %d descartada.", query_id);
        list_destroy_and_destroy_elements(instrucciones, free);
        close(cliente_fd);
        return;
    }

    nueva_query->id = query_id;
    nueva_query->socket_query_ctrl = cliente_fd; 
    nueva_query->instrucciones = instrucciones; // El puntero a la lista ahora pertenece a la struct
    nueva_query->prioridad = prioridad;       // No te olvides de guardar la prioridad
    nueva_query->estado = READY;

    // Encola la query y avisa al planificador
    // (Asumo que tu función agregar_a_ready() hace el lock y el sem_post)
    agregar_a_ready(nueva_query); 

    log_info(logger_master, "Query %d encolada en READY.", query_id);


/*
    int idx_worker = -1;
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].fd != -1 && workers[i].ocupado == false) {idx_worker = i; break;}
    }

    if (idx_worker == -1) {
        enviar_mensaje("NO_WORKER_AVAILABLE", cliente_fd);
        log_info(logger_master, "No hay workers libres para la Query %d", query_id);
        //Si n hay workers disponibles, tiene que sumarlo a la cola de READY (Fifo)
        query_t* nueva_query = malloc(sizeof(query_t));
        nueva_query->id = query_id;
        nueva_query->socket_query_ctrl = cliente_fd; 
        nueva_query->instrucciones = instrucciones; // Las instrucciones que ya recibiste
        nueva_query->estado = READY;


       list_add(cola_ready, nueva_query); 

       sem_post(&sem_queries_ready);

    }else {
        workers[idx_worker].ocupado = true;
        int fd_worker = workers[idx_worker].fd;
        int worker_id = workers[idx_worker].worker_id;

        t_paquete* paquete_para_worker = crear_paquete(QUERY_INSTRUCCION);
         for (int i = 0; i < list_size(instrucciones); i++) {
            char* instruccion = list_get(instrucciones, i);
            agregar_a_paquete(paquete_para_worker, instruccion, strlen(instruccion) + 1);
        }
        enviar_paquete(paquete_para_worker, fd_worker);
        eliminar_paquete(paquete_para_worker);
        
        send(fd_worker, &prioridad, sizeof(int), 0);
        send(fd_worker, &query_id, sizeof(int), 0);

        log_info(logger_master, "## Se envía la Query %d al Worker %d", query_id, worker_id);

        enviar_mensaje("QUERY_ASSIGNED", cliente_fd);

        // Crear hilo para redirigir mensajes Worker -> Query
        struct forward_args* args = malloc(sizeof(struct forward_args));
        args->fd_worker = fd_worker;
        args->fd_query = cliente_fd;

        pthread_t thread;
        pthread_create(&thread, NULL, (void*)forward_worker_to_query, args);
        pthread_detach(thread);
    }
    */
}

void* forward_worker_to_query(void* arg) {

    struct forward_args* args = (struct forward_args*)arg;
    int worker_fd = args->fd_worker;
    int worker_id = args->id_worker;
    int query_id = args->id_query;
    int query_fd = args->fd_query;
    int idx_worker = args->idx_worker;

    while (1) {
        char* msg = recibir_mensaje(worker_fd, logger_master);
        if (!msg) break; // worker desconectado

        if (strncmp(msg, "FINALIZADA:", 11) == 0) {
            enviar_mensaje(msg, query_fd);
            free(msg);
            break;
        }
        enviar_mensaje(msg, query_fd);
        free(msg);
    }

    // Liberar el worker y setear el tiempo de bloqueo
    pthread_mutex_lock(&mutex_workers);
    workers[idx_worker].ocupado = false;
    workers[idx_worker].last_query_end_time = time(NULL);
    log_info(logger_master, "Worker %d liberado y bloqueado por %d segundos.", worker_id, WORKER_BLOCK_TIME);
    sem_post(&sem_workers_libres);
    pthread_mutex_unlock(&mutex_workers);

    close(query_fd);
    free(args);
    return NULL;
}
