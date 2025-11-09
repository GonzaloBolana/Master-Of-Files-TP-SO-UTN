#include <../../utils/src/comunicacion.h>
#include <storage_fs.h>
#include <pthread.h>
#include <limits.h>

#define MAX_CLIENTES 10

t_log *logger_storage;
t_config* config_storage;
char* punto_montaje;

t_bitarray* g_bitmap; 
int block_size;

void atender_worker(void* argumentos);

int main(int argc, char* argv[]) 
{

    logger_storage = iniciar_logger("Storage.log", "STORAGE-LOG Inicializado", 1, LOG_LEVEL_INFO);
    config_storage = iniciar_config("storage.config");
    block_size = config_get_int_value(config_storage, "BLOCK_SIZE");
    char* puerto_escucha = config_get_string_value(config_storage, "PUERTO_ESCUCHA");
    punto_montaje = config_get_string_value(config_storage, "PUNTO_MONTAJE");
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

/* Definida en storage_fs.c
void mkdir_recursive(const char *path) {
    char tmp[PATH_MAX];
    char *p = NULL;
    size_t len;

    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    if (tmp[len - 1] == '/')
        tmp[len - 1] = 0;

    for (p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}
*/
/*
Lo muevo a otro archivo, para pruebas
void crear_file_tag(char* nombre_file, char* tag) {
    char path_file[PATH_MAX];
    char path_tag[PATH_MAX];
    char path_metadata[PATH_MAX];
    char path_logical[PATH_MAX];

    sprintf(path_file, "%s/files/%s", punto_montaje, nombre_file);
    sprintf(path_tag, "%s/%s", path_file, tag);
    sprintf(path_metadata, "%s/metadata.config", path_tag);
    sprintf(path_logical, "%s/logical_blocks", path_tag);

  mkdir_recursive(punto_montaje);
mkdir_recursive(path_file);
mkdir_recursive(path_tag);
mkdir_recursive(path_logical);

    printf("Intentando crear: %s\n", path_metadata);

    FILE* f = fopen(path_metadata, "w");
    if (f == NULL) {
        perror("Error al crear metadata.config");
        return;
    }

    fprintf(f, "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");
    fclose(f);

    printf("File %s:%s creado correctamente en %s\n", nombre_file, tag, path_tag);
}
//Consigna: Esta operación creará un nuevo File dentro del FS.
//Para ello recibirá el nombre del File y un Tag inicial para crearlo.
//Deberá crear el archivo de metadata en estado WORK_IN_PROGRESS y no asignarle ningún bloque.

//TO DO

void crear_tag(char* file_origen, char* tag_origen, char* tag_dest);

void eliminar_tag(char* nombre_file, char* tag);

void truncar_file_tag(char* nombre_file, char* tag, int nuevo_tam);

//los que faltan
*/