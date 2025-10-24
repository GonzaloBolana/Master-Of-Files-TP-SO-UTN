#include <../../utils/src/comunicacion.h>
#include <pthread.h>

#define BLOCK_SIZE 128 
#define MAX_CLIENTES 10

t_log *logger_storage;
t_config* config_storage;


void atender_worker(void* argumentos);

int main(int argc, char* argv[]) 
{

    logger_storage = iniciar_logger("Storage.log", "STORAGE-LOG Inicializado", 1, LOG_LEVEL_INFO);
    config_storage = iniciar_config("storage.config");
    int block_size = config_get_int_value(config_storage, "BLOCK_SIZE");
    char* puerto_escucha = config_get_string_value(config_storage, "PUERTO_ESCUCHA");
    log_info(logger_storage, "## STORAGE inicializado - Puerto: %s - BLOCK_SIZE: %d", puerto_escucha, block_size);
    int server_fd = iniciar_servidor(puerto_escucha, logger_storage);  //IP y puerto sacados de la seccion de arch de config en Storage-consignas
    
    if (server_fd == -1) {
        log_error(logger_storage, "Error al iniciar servidor Storage.");
        terminar_programa(server_fd, logger_storage, config_storage);
        return -1;
    }

        log_info(logger_storage, "## Servidor escuchando conexiones entrantes...");
        int id_worker = 1;


    while (1) {
        int cliente_fd = esperar_cliente(server_fd, logger_storage);
        if (cliente_fd == -1) {
            log_error(logger_storage, "Error al aceptar conexión de Worker.");
        }
        
        log_info(logger_storage, "Worker %d conectado.", id_worker);
    
        send(cliente_fd, &block_size, sizeof(int), 0);
        log_info(logger_storage, "Tamaño de bloque enviado: %d", block_size);

        t_args_worker* args = malloc(sizeof(t_args_worker));
            args->fd = cliente_fd;
            args->id = id_worker;
            args->size = block_size;
        
        // 2. Creamos un hilo para atender al worker
        pthread_t hilo_worker;
        if (pthread_create(&hilo_worker, NULL, (void*)atender_worker, (void*)args) != 0) {
            log_error(logger_storage, "Error al crear hilo para Worker %d", id_worker);
            free(args);
            close(cliente_fd);
        } else {
            pthread_detach(hilo_worker); // El hilo se libera solo al terminar
            id_worker++; // Incrementamos el ID para el próximo worker
        }

    }
    close(server_fd);
    log_destroy(logger_storage);
    return 0;
}

void atender_worker(void* argumentos)
{
    t_args_worker* args = (t_args_worker*)argumentos;
    int socket_worker = args->fd;
    int id_worker = args->id;
    int block_size = args->size;
    free(args); // Liberamos la memoria de los argumentos


    while (1) {

        char* recibido = recibir_mensaje(socket_worker, logger_storage);
        
        if (recibido == NULL) {
            break;
        }
        if (strncmp(recibido, "READ", 4) == 0) {
            char* filetag = recibido + 5; // salta "READ "
            log_info(logger_storage, "## Worker %d: operación READ sobre %s", id_worker, filetag);
            log_info(logger_storage, "## Worker %d: resultado 'ValorSimulado'", id_worker);
        }
        else if (strncmp(recibido, "WRITE", 5) == 0) {
            char* filetag = strtok(recibido + 6, "|");
            char* valor = strtok(NULL, "|");
            log_info(logger_storage, "## Worker %d: operación WRITE sobre %s - valor: %s", id_worker, filetag, valor);
        }
        else if (strncmp(recibido, "FIN", 3) == 0) {
            log_info(logger_storage, "## Worker %d: ejecución finalizada.", id_worker);
            free(recibido);
            break;
        }
        else {
            log_warning(logger_storage, "## Worker %d: instrucción desconocida: %s", id_worker, recibido);
        }

        free(recibido);
    }
    log_info(logger_storage, "## Worker %d desconectado.", id_worker);
    close(socket_worker);
}