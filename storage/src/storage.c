#include "storage.h"

t_log *logger_storage;
t_config *config_storage;
t_bitarray *g_bitmap = NULL;
char *punto_montaje;
int workers_connected = 0;
pthread_mutex_t mutex_workers_count = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_bitmap;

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
        send(fd_worker, &block_size, sizeof(int), 0);

        // 2. Recibimos ID del Worker (IMPORTANTE: El Worker debe mandarlo)
        int worker_id = 0;
        if (recv(fd_worker, &worker_id, sizeof(int), MSG_WAITALL) <= 0)
        {
            log_error(logger_storage, "Falló handshake con Worker");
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
    if (path_hash_index)
        free(path_hash_index);
    close(server_fd);
    return 0;
}
char *recibir_cadena_del_worker(int socket_fd)
{
    int size = 0;
    if (recv(socket_fd, &size, sizeof(int), MSG_WAITALL) <= 0)
    {
        return NULL;
    }
    if (size <= 0 || size > 4096)
    {
        log_error(logger_storage, "recibir_cadena_del_worker: tamaño inválido: %d", size);
        return NULL;
    }
    char *buffer = malloc(size + 1);
    if (!buffer)
        return NULL;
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
void procesar_operacion_worker(int fd_worker)
{
    while (1)
    {
        // 1. Recibir SOLO el OpCode primero
        op_code op = recibir_operacion(fd_worker);
        if (op == -1)
            return;
        int q_id = 0;
        switch (op)
        {
        case OP_CREATE:
        {
            recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL);
            char *file = recibir_cadena_del_worker(fd_worker);
            char *tag = recibir_cadena_del_worker(fd_worker);

            if (file && tag)
            {
                log_info(logger_storage, "Operación: CREATE %s:%s", file, tag);
                if (crear_file_tag(file, tag, q_id) == 0)
                {
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                else
                {
                    int resp = -1;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
            }
            else
            {
                log_error(logger_storage, "Error recibiendo datos de CREATE");
            }

            if (file)
                free(file);
            if (tag)
                free(tag);
            break;
        }

        case OP_TRUNCATE:
        {
            // Worker manda: [LFN][FILE] [LT][TAG] [SIZE_T]
            recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL);
            char *file = recibir_cadena_del_worker(fd_worker);
            char *tag = recibir_cadena_del_worker(fd_worker);

            size_t nuevo_tam = 0;
            recv(fd_worker, &nuevo_tam, sizeof(size_t), MSG_WAITALL);

            if (file && tag)
            {
                log_info(logger_storage, "Operación: TRUNCATE %s:%s -> %ld bytes", file, tag, nuevo_tam);
                truncar_file_tag(file, tag, nuevo_tam, q_id);

                int resp = RESP_OK;
                send(fd_worker, &resp, sizeof(int), 0);
            }
            if (file)
                free(file);
            if (tag)
                free(tag);
            break;
        }

        case OP_TAG:
        {
            // Worker manda: [LFN][FILE_O] [LT][TAG_O] [LFN][FILE_D] [LT][TAG_D]
            recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL);
            char *f_orig = recibir_cadena_del_worker(fd_worker);
            char *t_orig = recibir_cadena_del_worker(fd_worker);
            char *f_dest = recibir_cadena_del_worker(fd_worker);
            char *t_dest = recibir_cadena_del_worker(fd_worker);

            if (f_orig && t_orig && f_dest && t_dest)
            {
                log_info(logger_storage, "Operación: TAG %s:%s -> %s:%s", f_orig, t_orig, f_dest, t_dest);

                if (crear_tag(f_orig, t_orig, t_dest, q_id) == 0)
                {
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                else
                {
                    int resp = -1; // RESP_ERROR
                    send(fd_worker, &resp, sizeof(int), 0);
                }
            }
            if (f_orig)
                free(f_orig);
            if (t_orig)
                free(t_orig);
            if (f_dest)
                free(f_dest);
            if (t_dest)
                free(t_dest);
            break;
        }

        case OP_DELETE:
        {

            recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL);
            char *file = recibir_cadena_del_worker(fd_worker);
            char *tag = recibir_cadena_del_worker(fd_worker);

            if (file && tag)
            {
                log_info(logger_storage, "Operación: DELETE %s:%s", file, tag);
                eliminar_tag(file, tag, q_id);

                int resp = RESP_OK;
                send(fd_worker, &resp, sizeof(int), 0);
            }
            if (file)
                free(file);
            if (tag)
                free(tag);
            break;
        }

        case OP_COMMIT:
        {

            recv(fd_worker, &q_id, sizeof(int), MSG_WAITALL);
            char *file = recibir_cadena_del_worker(fd_worker);
            char *tag = recibir_cadena_del_worker(fd_worker);

            if (file && tag)
            {
                log_info(logger_storage, "Operación: COMMIT %s:%s", file, tag);
                if (marcar_commit(file, tag, q_id) == 0)
                {
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                else
                {
                    int resp = -1;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
            }
            if (file)
                free(file);
            if (tag)
                free(tag);
            break;
        }
        case OP_STORAGE_PEDIR_BLOQUE:
        {
            int query_id = 0;
            int nro_pag = 0;

            if (recv(fd_worker, &query_id, sizeof(int), MSG_WAITALL) <= 0)
                return;
            if (recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL) <= 0)
                return;

            char *filetag = recibir_cadena_del_worker(fd_worker);
            if (!filetag)
            {
                log_error(logger_storage, "PEDIR_BLOQUE: no se pudo recibir filetag");
                int status = -1;
                send(fd_worker, &status, sizeof(int), 0);
                break;
            }

            log_info(logger_storage, "##Query %d - PEDIR BLOQUE %s Pagina: %d",
                     query_id, filetag, nro_pag);

            char *file = strdup(filetag);
            char *tag = strchr(file, ':');

            if (!tag)
            {
                log_error(logger_storage, "PEDIR_BLOQUE: Formato invalido '%s'", filetag);
                int status = -1;
                send(fd_worker, &status, sizeof(int), 0);
                free(file);
                free(filetag);
                break;
            }

            *tag = '\0';
            tag++; // apunta al nombre del tag

            void *datos = leer_bloque_logico(file, tag, nro_pag, query_id);

            if (!datos)
            {
                log_error(logger_storage, "PEDIR_BLOQUE: Error leyendo bloque");
                int status = -1;
                send(fd_worker, &status, sizeof(int), 0);
                free(file);
                free(filetag);
                break;
            }
            int status = 0; // RESP_OK
            send(fd_worker, &status, sizeof(int), 0);

            int total = 0;
            while (total < block_size)
            {
                int s = send(fd_worker, datos + total, block_size - total, 0);
                if (s <= 0)
                {
                    log_error(logger_storage, "PEDIR_BLOQUE: ERROR enviando bloque");
                    break;
                }
                total += s;
            }

            free(datos);
            free(file);
            free(filetag);
            break;
        }

        case OP_STORAGE_ENVIAR_BLOQUE:
        {
            int query_id_local = 0;
            int nro_pag = 0;

            recv(fd_worker, &query_id_local, sizeof(int), MSG_WAITALL);
            recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL);

            char *filetag = recibir_cadena_del_worker(fd_worker);
            void *datos = malloc(block_size);
            recv(fd_worker, datos, block_size, MSG_WAITALL);

            if (filetag)
            {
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
                        send(fd_worker, &resp, sizeof(int), 0);
                    }
                    else
                    {
                        int resp = RESP_OK;
                        send(fd_worker, &resp, sizeof(int), 0);
                    }
                }
                else
                {
                    int resp = -1;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                free(file);
            }
            if (filetag)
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

void *atender_cliente_hilo(void *arg)
{
    t_worker_info *info = (t_worker_info *)arg;
    int fd = info->fd;
    int id = info->id;
    free(info);

    procesar_operacion_worker(fd);

    pthread_mutex_lock(&mutex_workers_count);
    workers_connected--;
    log_info(logger_storage, "## Se desconecta el Worker %d - Cantidad de Workers: %d",
             id, workers_connected);
    pthread_mutex_unlock(&mutex_workers_count);

    close(fd);
    return NULL;
}
