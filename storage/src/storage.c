#include "storage.h"

t_log *logger_storage;
t_config *config_storage;
t_bitarray *g_bitmap = NULL;
char *punto_montaje;
int workers_connected = 0;
pthread_mutex_t mutex_workers_count = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_bitmap;
pthread_mutex_t mutex_metada;


static int server_fd = -1;

int main(int argc, char *argv[])
{
    char *archivo_config = argv[1];
    logger_storage = iniciar_logger("Storage.log", "STORAGE", 1, LOG_LEVEL_INFO);
    config_storage = iniciar_config(archivo_config);

    if (!config_storage)
    {
        log_error(logger_storage, "No se pudo abrir storage.config");
        return EXIT_FAILURE;
    }

    punto_montaje = config_get_string_value(config_storage, "PUNTO_MONTAJE");
    char *puerto = config_get_string_value(config_storage, "PUERTO_ESCUCHA");

    if (!punto_montaje || !puerto)
    {
        log_error(logger_storage, "Config incompleta: PUNTO_MONTAJE/PUERTO_ESCUCHA obligatorios");
        return EXIT_FAILURE;
    }

    pthread_mutex_init(&mutex_bitmap, NULL);
    storage_fs_init(punto_montaje, logger_storage);

    if (block_size <= 0)
    {
        log_error(logger_storage, "Error crítico: BLOCK_SIZE no se cargó correctamente desde superblock.config");
        return EXIT_FAILURE;
    }

    server_fd = iniciar_servidor(puerto, logger_storage);
    if (server_fd == -1)
    {
        log_error(logger_storage, "No se pudo iniciar servidor en puerto %s", puerto);
        return EXIT_FAILURE;
    }

    log_info(logger_storage, "## STORAGE inicializado - Puerto: %s - BLOCK_SIZE: %d - PUNTO_MONTAJE: %s",
             puerto, block_size, punto_montaje);

    while (1)
    {
        int fd_worker = esperar_cliente(server_fd, logger_storage);
        if (fd_worker < 0)
            continue;

        // 1. Mandamos Block Size (Protocolo)
        if (send(fd_worker, &block_size, sizeof(int), MSG_NOSIGNAL) == -1) {
            log_error(logger_storage, "Error enviando handshake. Cerrando socket.");
            close(fd_worker);
            continue;
        }

        // 2. Recibimos ID del Worker (IMPORTANTE: El Worker debe mandarlo)
        int worker_id = 0;
        if (recv(fd_worker, &worker_id, sizeof(int), MSG_WAITALL) <= 0)
        {
            log_warning(logger_storage, "Falló handshake con Worker (se desconectó antes de enviar ID)");
            close(fd_worker);
            continue;
        }

        // 3. Actualizamos contador y LOGUEAMOS
        pthread_mutex_lock(&mutex_workers_count);
        workers_connected++;
        log_info(logger_storage, "## Se conecta el Worker %d - Cantidad de Workers: %d",
                 worker_id, workers_connected);
        pthread_mutex_unlock(&mutex_workers_count);

        pthread_t thread_id;
        t_worker_info *info = malloc(sizeof(t_worker_info));
        info->fd = fd_worker;
        info->id = worker_id;

        if (pthread_create(&thread_id, NULL, atender_cliente_hilo, (void *)info) != 0)
        {
            free(info);
            close(fd_worker);
            continue;
        }
        pthread_detach(thread_id);
    }

    config_destroy(config_storage);
    log_destroy(logger_storage);
    config_destroy(blocks_hash_config);
    if (path_hash_index) free(path_hash_index);
    close(server_fd);
    return 0;
}



char *recibir_cadena_del_worker(int socket_fd)
{
    int size = 0;

    if (recv(socket_fd, &size, sizeof(int), MSG_WAITALL) <= 0) return NULL;

    if (size <= 0 || size > 4096) return NULL;

    char *buffer = malloc(size + 1);
    if (!buffer) return NULL;
    int recibidos = 0;
    while (recibidos < size)
    {
        int r = recv(socket_fd, buffer + recibidos, size - recibidos, MSG_WAITALL);
        if (r <= 0)
        {
            free(buffer);
            return NULL;
        }
        recibidos += r;
    }
    buffer[size] = '\0';
    return buffer;
}

void *atender_cliente_hilo(void *arg)
{
    t_worker_info *info = (t_worker_info *)arg;
    int fd = info->fd;
    int id = info->id;
    free(info);

    procesar_operacion_worker(fd);

    pthread_mutex_lock(&mutex_workers_count);
    workers_connected--;
    log_info(logger_storage, "## Se desconecta el Worker %d - Cantidad de Workers: %d", id, workers_connected);
    pthread_mutex_unlock(&mutex_workers_count);

    close(fd);
    return NULL;
}

void procesar_operacion_worker(int fd_worker)
{
    while (1)
    {
        // 1. Recibir SOLO el OpCode primero
        op_code op = recibir_operacion(fd_worker);
        if (op == -1 || op == 0) return;
        
        int q_id = 0;
        switch (op)
        {
        case OP_CREATE:
        {
            // Validamos cada recv
            if (recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL) <= 0) return;
            
            char *file = recibir_cadena_del_worker(fd_worker);
            if (!file) return; // Si falla, salimos (Worker muerto)
            
            char *tag = recibir_cadena_del_worker(fd_worker);
            if (!tag) { free(file); return; } // Liberamos el anterior antes de salir

            log_info(logger_storage, "Operación: CREATE %s:%s", file, tag);
            
            int resp = (crear_file_tag(file, tag, q_id) == 0) ? RESP_OK : -1;
            
            // Usamos MSG_NOSIGNAL
            send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);

            free(file);
            free(tag);
            break;
        }

        case OP_TRUNCATE:
        {
            if (recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL) <= 0) return;
            
            char *file = recibir_cadena_del_worker(fd_worker);
            if (!file) return;
            
            char *tag = recibir_cadena_del_worker(fd_worker);
            if (!tag) { free(file); return; }

            size_t nuevo_tam = 0;
            if (recv(fd_worker, &nuevo_tam, sizeof(size_t), MSG_WAITALL) <= 0) {
                free(file); free(tag); return;
            }

            log_info(logger_storage, "Operación: TRUNCATE %s:%s -> %ld bytes", file, tag, nuevo_tam);
            truncar_file_tag(file, tag, nuevo_tam, q_id);

            int resp = RESP_OK;
            send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);

            free(file);
            free(tag);
            break;
        }

        case OP_TAG:
        {
            // Worker manda: [LFN][FILE_O] [LT][TAG_O] [LFN][FILE_D] [LT][TAG_D]
            if (recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL) <= 0) return;
            // Cadena de recepciones seguras
            char *f_orig = recibir_cadena_del_worker(fd_worker);
            if (!f_orig) return;
            
            char *t_orig = recibir_cadena_del_worker(fd_worker);
            if (!t_orig) { free(f_orig); return; }
            
            char *f_dest = recibir_cadena_del_worker(fd_worker);
            if (!f_dest) { free(f_orig); free(t_orig); return; }
            
            char *t_dest = recibir_cadena_del_worker(fd_worker);
            if (!t_dest) { free(f_orig); free(t_orig); free(f_dest); return; }

            log_info(logger_storage, "Operación: TAG %s:%s -> %s:%s", f_orig, t_orig, f_dest, t_dest);

            int resp = (crear_tag(f_orig, t_orig, t_dest, q_id) == 0) ? RESP_OK : -1;
            send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);

            free(f_orig); free(t_orig); free(f_dest); free(t_dest);
            break;
        }

        case OP_DELETE:
        {

            if (recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL) <= 0) return;
            
            char *file = recibir_cadena_del_worker(fd_worker);
            if (!file) return;
            
            char *tag = recibir_cadena_del_worker(fd_worker);
            if (!tag) { free(file); return; }

            log_info(logger_storage, "Operación: DELETE %s:%s", file, tag);
            eliminar_tag(file, tag, q_id);

            int resp = RESP_OK;
            send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);

            free(file);
            free(tag);
            break;

        }

        case OP_COMMIT:
        {

            if (recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL) <= 0) return;
            
            char *file = recibir_cadena_del_worker(fd_worker);
            if (!file) return;
            
            char *tag = recibir_cadena_del_worker(fd_worker);
            if (!tag) { free(file); return; }

            log_info(logger_storage, "Operación: COMMIT %s:%s", file, tag);
            
            int resp = (marcar_commit(file, tag, q_id) == 0) ? RESP_OK : -1;
            send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);

            free(file);
            free(tag);
            break;
        }
        case OP_STORAGE_PEDIR_BLOQUE:
        {
            int query_id = 0;
            int nro_pag = 0;

            if (recv(fd_worker, &query_id, sizeof(int), MSG_WAITALL) <= 0) return;
            if (recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL) <= 0) return;

            char *filetag = recibir_cadena_del_worker(fd_worker);
            if (!filetag) return;

            log_info(logger_storage, "##Query %d - PEDIR BLOQUE %s Pagina: %d", query_id, filetag, nro_pag);

            char *file = strdup(filetag);
            char *tag = strchr(file, ':');

            // Si el formato es inválido, respondemos error pero NO matamos el storage
            if (!tag) {
                int status = -1;
                send(fd_worker, &status, sizeof(int), MSG_NOSIGNAL);
                free(file); free(filetag);
                break;
            }

            *tag = '\0';
            tag++; 

            void *datos = leer_bloque_logico(file, tag, nro_pag, query_id);

            if (!datos) {
                int status = -1;
                send(fd_worker, &status, sizeof(int), MSG_NOSIGNAL);
                free(file); free(filetag);
                break;
            }
            
            int status = 0; // RESP_OK
            send(fd_worker, &status, sizeof(int), MSG_NOSIGNAL);

            // Enviar datos
            if (send(fd_worker, datos, block_size, MSG_NOSIGNAL) == -1) {
                 log_warning(logger_storage, "Error enviando bloque (Worker cayó)");
                 free(datos); free(file); free(filetag);
                 return; // Salir del hilo
            }

            free(datos); free(file); free(filetag);
            break;
        }

        case OP_STORAGE_ENVIAR_BLOQUE:
        {
            int query_id_local = 0;
            int nro_pag = 0;

            if (recv(fd_worker, &query_id_local, sizeof(int), MSG_WAITALL) <= 0) return;
            if (recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL) <= 0) return;

            char *filetag = recibir_cadena_del_worker(fd_worker);
            if (!filetag) return;

            void *datos = malloc(block_size);
            if (recv(fd_worker, datos, block_size, MSG_WAITALL) <= 0) {
                free(filetag); free(datos); return;
            }

            char *file = strdup(filetag);
            char *tag = strchr(file, ':');

            if (tag)
            {
                *tag = '\0';
                tag++;

                if (escribir_bloque_logico(file, tag, nro_pag, datos, query_id_local) != 0)
                {
                    log_error(logger_storage, "Error crítico: Escritura rechazada en %s:%s", file, tag);
                    int resp = -1;
                    send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);
                }
                else
                {
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);
                }
            }
            else
            {
                int resp = -1;
                send(fd_worker, &resp, sizeof(int), MSG_NOSIGNAL);
            }
            free(file);
            free(filetag);
            free(datos);
            break;
        }

        default:
            log_warning(logger_storage, "OpCode desconocido: %d", op);
            break;
        }
    }
}
