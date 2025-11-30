#include <../../utils/src/comunicacion.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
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


int main(int argc, char* argv[])
{

    char* archivo_config = argv[1]; 

    signal(SIGPIPE, SIG_IGN);
    // inicializar tabla workers
    for (int i = 0; i < MAX_WORKERS; i++) { workers[i].fd = -1; workers[i].worker_id = -1; workers[i].ocupado = false; }
    logger_master = iniciar_logger("Master.log", "MASTER-LOG", 1, LOG_LEVEL_INFO);
    log_info(logger_master, "MASTER-LOG Inicializado");
    config_master = iniciar_config(archivo_config);

    char* puerto_escucha = config_get_string_value(config_master, "PUERTO_ESCUCHA");
    char* algoritmo_planificacion = config_get_string_value(config_master, "ALGORITMO_PLANIFICACION");
    if (algoritmo_planificacion == NULL) {
    log_error(logger_master, "No se pudo leer ALGORITMO_PLANIFICACION del config.");
    exit(EXIT_FAILURE);
}
    tiempo_aging = config_get_int_value(config_master, "TIEMPO_AGING");
   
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
//1. Seleccion del algoritmo de planificación. Ahora si que tomamos el archivo config lo que dice y no forzamos uno o el otro.
pthread_t hilo_plani;

if (strcmp(algoritmo_planificacion, "FIFO") == 0) 
{
    log_info(logger_master, "Iniciando planificador FIFO...");
    if (pthread_create(&hilo_plani, NULL, planificador_fifo, NULL) != 0) {
        log_error(logger_master, "Error creando hilo planificador FIFO");
        exit(EXIT_FAILURE);
    }
}
else if (strcmp(algoritmo_planificacion, "PRIORIDADES") == 0) 
{
    log_info(logger_master, "Iniciando planificador por PRIORIDADES con AGING...");
    if (pthread_create(&hilo_plani, NULL, planificador_prioridades_aging, NULL) != 0) {
        log_error(logger_master, "Error creando hilo planificador de PRIORIDADES");
        exit(EXIT_FAILURE);
    }
}
else 
{
    log_error(logger_master, "Algoritmo de planificación desconocido: %s", algoritmo_planificacion);
    exit(EXIT_FAILURE);
}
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
    if (recv(cliente_fd, &worker_id, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger_master, "No se pudo recibir el ID de un Worker. Desconectando.");
        close(cliente_fd);
        return;
    }

    pthread_mutex_lock(&mutex_workers);

    int pos = -1;
    bool es_reconeccion = false;

    // 1. Buscar si el Worker YA EXISTE (por ID)
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (workers[i].worker_id == worker_id) {
            pos = i;
            es_reconeccion = true;
            break;
        }
    }
    // 2. Si no existe, buscar un slot LIBRE
    if (pos == -1) {
        for (int i = 0; i < MAX_WORKERS; i++) {
            if (workers[i].fd == -1) {
                pos = i;
                break;
            }
        }
    }
    if (pos != -1) {
        workers[pos].fd = cliente_fd;
        workers[pos].worker_id = worker_id;
        workers[pos].ocupado = false;
        
        if (!es_reconeccion) {
            workers_count++; // Solo sumamos si es NUEVO
            log_info(logger_master, "## Se conecta el Worker %d - Cantidad total de Workers: %d", worker_id, workers_count);
        } else {
            log_info(logger_master, "## Worker %d reconectado - Total: %d", worker_id, workers_count);
        }

        sem_post(&sem_workers_libres);
    } else {
        log_error(logger_master, "Rechazado Worker %d: Tabla llena.", worker_id);
        close(cliente_fd);
    }

    pthread_mutex_unlock(&mutex_workers);
}

void query_conexion(int cliente_fd){

    op_code codigo = recibir_operacion(cliente_fd);

    if (codigo <= 0) {
        log_error(logger_master, "Cliente desconectado o error de socket.");
        close(cliente_fd);
        return;
    }
    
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

    int prioridad;

    if (recv(cliente_fd, &prioridad, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger_master, "No se pudo recibir la prioridad de la Query.");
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
    nueva_query->instrucciones = instrucciones; 
    nueva_query->prioridad = prioridad;       
    nueva_query->estado = READY;
    nueva_query->pc = 0;


    agregar_a_ready(nueva_query); 

    log_info(logger_master, "Query %d encolada en READY.", query_id);

}

void* forward_worker_to_query(void* arg) {

    struct forward_args* args = (struct forward_args*)arg;
    int worker_fd = args->fd_worker;
    int worker_id = args->id_worker;
    int query_id = args->id_query;
    int query_fd = args->fd_query;
    int idx_worker = args->idx_worker;
    query_t* query = args->query;
    bool desalojada = false;
    bool error_desconexion = false;

    while (1) {
    op_code op;
        if (recv(worker_fd, &op, sizeof(op_code), MSG_WAITALL) <= 0) {
            pthread_mutex_lock(&mutex_workers);

            // Limpiamos el slot del worker
            workers[idx_worker].fd = -1;
            workers[idx_worker].worker_id = -1;
            workers[idx_worker].ocupado = false;
            workers_count--;

            log_info(logger_master, "## Se desconecta el Worker %d - Se finaliza la Query %d - Cantidad total de Workers: %d", 
                     worker_id, query_id, workers_count);

            log_info(logger_master, "## Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION",
                     query_id, query->prioridad, worker_id);

            pthread_mutex_unlock(&mutex_workers);

            error_desconexion = true;
            break;
        }

    if (op == WORKER_DATO_LECTURA) // (Asumimos un op_code para READ)
        {
            char* msg = recibir_mensaje(worker_fd, logger_master); // Recibimos el mensaje (sin op_code)
            if (msg == NULL) {
            log_error(logger_master, "Error al recibir datos de lectura del Worker (retornó NULL).");
            break; // Tratamos esto como desconexión/error del worker
            }
            log_info(logger_master, "## Se envía un mensaje de lectura de la Query %d en el Worker %d al Query Control", query_id, worker_id);
            enviar_mensaje(msg, query_fd); // Reenviar mensajes intermedios (ej: READ)
            free(msg);
        }
else if (op == WORKER_FIN_OK) // (Asumimos un op_code para FIN)
        {
            log_info(logger_master, "## Se terminó la Query %d en el Worker %d", query_id, worker_id);
            enviar_mensaje("FINALIZADA:OK", query_fd); 
            log_info(logger_master, "## Se desconecta un Query Control. Se finaliza la Query %d con prioridad %d. Nivel multiprocesamiento %d",query_id, query->prioridad, workers_count);
            break;
        }
        else if (op == WORKER_DESALOJADO_PC) // (Asumimos un op_code para DESALOJO)
        {
            int pc_recibido;
            recv(worker_fd, &pc_recibido, sizeof(int), MSG_WAITALL);
            query->pc = pc_recibido; // <-- Actualizamos el PC
            desalojada = true;
            break;
        }
        else if (op == WORKER_ERROR) 
        {
            log_error(logger_master, "## Finaliza la query %d en el Worker %d por ERROR", query_id, worker_id);
            
            // Avisamos al Query Control para que termine y no se quede colgado
            enviar_mensaje("FINALIZADA:ERROR", query_fd); 
            
            log_info(logger_master, "## Se desconecta un Query Control. Se finaliza la Query %d con ERROR.", query_id);
            
            break; // Salimos del while para liberar al Worker
        }

    }

    // LIBERAR WORKER (Solo si no se murió)
    if (!error_desconexion) {
        pthread_mutex_lock(&mutex_workers);
        workers[idx_worker].ocupado = false;
        workers[idx_worker].query_asignada = NULL;

        log_info(logger_master, "Worker %d liberado (pasa a estar disponible).", worker_id);
        sem_post(&sem_workers_libres);
        pthread_mutex_unlock(&mutex_workers);
    }

if (desalojada) {
        agregar_a_ready(query);
    } else {
        close(query_fd);
        if (query->instrucciones)
            list_destroy_and_destroy_elements(query->instrucciones, free);
        free(query);
    }

    free(args);
    return NULL;
}

