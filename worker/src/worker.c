#include "worker.h"

t_log* logger_worker;
t_config* config_worker;
int fd_storage;    
int fd_master;
int block_size;
int retardo_memoria;
char* path_queries;

int abortar_query_actual = 0; 


int main(int argc, char* argv[])
{
    if (argc < 3) {
        printf("Error: Faltan argumentos. Uso: ./worker [config_path] [worker_id]\n");
        return EXIT_FAILURE;
    }

    char* archivo_config = argv[1];
    int id_worker = atoi(argv[2]);

    logger_worker = iniciar_logger("Worker.log", "WORKER", 1, LOG_LEVEL_INFO);
    config_worker = iniciar_config(archivo_config);
    log_info(logger_worker, "Iniciando Worker con ID: %d", id_worker);

    char* ip_master   = config_get_string_value(config_worker, "IP_MASTER");
    char* port_master = config_get_string_value(config_worker, "PUERTO_MASTER");
    char* ip_storage  = config_get_string_value(config_worker, "IP_STORAGE");
    char* port_storage= config_get_string_value(config_worker, "PUERTO_STORAGE");
    int tam_memoria   = config_get_int_value(config_worker, "TAM_MEMORIA");
    retardo_memoria   = config_get_int_value(config_worker, "RETARDO_MEMORIA");
    path_queries      = config_get_string_value(config_worker, "PATH_QUERIES");
    
    if (path_queries == NULL) {
        path_queries = "PATH_NO_DEFINIDO"; // Valor por defecto para que no rompa
    }

   
    fd_storage = crear_conexion(ip_storage, port_storage, logger_worker);
    if (fd_storage <= 0) {
        log_error(logger_worker, "No se pudo conectar al Storage");
        exit(1);
    }


    recv(fd_storage, &block_size, sizeof(int), MSG_WAITALL);
    log_info(logger_worker, "BLOCK_SIZE recibido del Storage: %d", block_size);
    send(fd_storage, &id_worker, sizeof(int), 0);

    administrador_memoria = inicializar_memoria(tam_memoria, block_size);

    fd_master = crear_conexion(ip_master, port_master, logger_worker);
    if (fd_master <= 0) {
        log_error(logger_worker, "No se pudo conectar al Master");
        exit(1);
    }


    int tipo = 1;
    send(fd_master, &tipo, sizeof(int), 0);
    send(fd_master, &id_worker, sizeof(int), 0);

    while (1) {
        op_code codigo = recibir_operacion(fd_master);
        if (codigo == -1) break;

        if (codigo == QUERY_INSTRUCCION) {
            log_info(logger_worker, "DEBUG: Recibiendo paquete de instrucciones...");
            t_list* paquete_datos = recibir_paquete(fd_master);
            
            if (paquete_datos == NULL || list_is_empty(paquete_datos)) {
                log_error(logger_worker, "ERROR: Paquete vacío o nulo.");
                break;
            }

            log_info(logger_worker, "DEBUG: Extrayendo nombre del script...");
            char* raw_nombre = (char*)list_get(paquete_datos, 0);
            
            if (raw_nombre == NULL) {
                log_error(logger_worker, "ERROR: Nombre del script es NULL.");
                break;
            }

            char* nombre_script = strdup(raw_nombre);
            log_info(logger_worker, "DEBUG: Nombre script: %s", nombre_script);
            
            list_destroy_and_destroy_elements(paquete_datos, free);

            int prioridad, query_id, pc_inicial;
            recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
            recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);
            recv(fd_master, &pc_inicial, sizeof(int), MSG_WAITALL);

            log_info(logger_worker, "DEBUG: Recibidos ints. QueryID: %d. Path Queries: %s", query_id, path_queries);

            t_list* instrucciones = leer_script_del_disco(nombre_script);

            if (instrucciones != NULL) {
                log_info(logger_worker, "DEBUG: Ejecutando...");
                ejecutar_instrucciones(instrucciones, fd_master, query_id, pc_inicial);
            } else {
                log_error(logger_worker, "No se pudo leer el script.");
                op_code resp = WORKER_ERROR; 
                send(fd_master, &resp, sizeof(op_code), 0);
            }
            free(nombre_script);
        }

    }
    terminar_programa(fd_master, logger_worker, config_worker);
    return 0;
}
