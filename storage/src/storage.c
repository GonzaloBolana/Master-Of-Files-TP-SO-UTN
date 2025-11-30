#include "storage.h"

t_log* logger_storage;
t_config* config_storage;
t_bitarray* g_bitmap = NULL;
char* punto_montaje;
int workers_connected = 0; 
pthread_mutex_t mutex_workers_count = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_bitmap;

static int server_fd = -1;

int main(int argc, char* argv[])
{
    char* archivo_config = argv[1];
    logger_storage = iniciar_logger("Storage.log", "STORAGE", 1, LOG_LEVEL_INFO);
    config_storage = iniciar_config(archivo_config);

    if (!config_storage) {
        log_error(logger_storage, "No se pudo abrir storage.config");
        return EXIT_FAILURE;
    }

    punto_montaje = config_get_string_value(config_storage, "PUNTO_MONTAJE");
    char* puerto = config_get_string_value(config_storage, "PUERTO_ESCUCHA");

    if (!punto_montaje || !puerto) {
        log_error(logger_storage, "Config incompleta: PUNTO_MONTAJE/PUERTO_ESCUCHA obligatorios");
        return EXIT_FAILURE;
    }
    
    pthread_mutex_init(&mutex_bitmap, NULL);
    storage_fs_init(punto_montaje, logger_storage);

    if (block_size <= 0) {
        log_error(logger_storage, "Error crítico: BLOCK_SIZE no se cargó correctamente desde superblock.config");
        return EXIT_FAILURE;
    }

    server_fd = iniciar_servidor(puerto, logger_storage);
    if (server_fd == -1) {
        log_error(logger_storage, "No se pudo iniciar servidor en puerto %s", puerto);
        return EXIT_FAILURE;
    }

    log_info(logger_storage, "## STORAGE inicializado - Puerto: %s - BLOCK_SIZE: %d - PUNTO_MONTAJE: %s",
             puerto, block_size, punto_montaje);

while (1) {
        int fd_worker = esperar_cliente(server_fd, logger_storage);
        if (fd_worker < 0) continue;

        // 1. Mandamos Block Size (Protocolo)
        send(fd_worker, &block_size, sizeof(int), 0);

        // 2. Recibimos ID del Worker (IMPORTANTE: El Worker debe mandarlo)
        int worker_id = 0;
        if (recv(fd_worker, &worker_id, sizeof(int), MSG_WAITALL) <= 0) {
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

        // Lanzamos hilo
        pthread_t thread_id;
        t_worker_info* info = malloc(sizeof(t_worker_info));
        info->fd = fd_worker;
        info->id = worker_id;

        if (pthread_create(&thread_id, NULL, atender_cliente_hilo, (void*)info) != 0) {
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

char* recibir_cadena_del_worker(int socket_fd) {
    int size;
    if (recv(socket_fd, &size, sizeof(int), MSG_WAITALL) <= 0) return NULL;
    
    // Validación básica
    if (size < 0 || size > 1024) return NULL; 

    char* buffer = malloc(size + 1);
    if (recv(socket_fd, buffer, size, MSG_WAITALL) <= 0) {
        free(buffer);
        return NULL;
    }
    buffer[size] = '\0'; // Asegurar terminador de string
    return buffer;
}

void procesar_operacion_worker(int fd_worker)
{
    while (1) {
        // 1. Recibir SOLO el OpCode primero
        op_code op = recibir_operacion(fd_worker);
        if (op == -1) {
            return; // Worker desconectado
        }

        // ¡OJO! NO leemos query_id acá, porque CREATE/TRUNCATE no lo mandan al inicio.
        // Lo leemos solo dentro de los cases que sí lo mandan (como PEDIR_BLOQUE).

        switch (op) {
            case OP_CREATE: {
                // Worker manda: [LFN][FILE] [LT][TAG]
                char* file = recibir_cadena_del_worker(fd_worker);
                char* tag = recibir_cadena_del_worker(fd_worker);
                
                if (file && tag) {
                    log_info(logger_storage, "Operación: CREATE %s:%s", file, tag);
                    if (crear_file_tag(file, tag) == 0) {
                        int resp = RESP_OK; 
                        send(fd_worker, &resp, sizeof(int), 0);
                    } else {
                        int resp = -1; 
                        send(fd_worker, &resp, sizeof(int), 0);
                    }

                } else {
                    log_error(logger_storage, "Error recibiendo datos de CREATE");
                }
                
                if(file) free(file); 
                if(tag) free(tag);
                break;
            }

            case OP_TRUNCATE: {
                // Worker manda: [LFN][FILE] [LT][TAG] [SIZE_T]
                char* file = recibir_cadena_del_worker(fd_worker);
                char* tag = recibir_cadena_del_worker(fd_worker);
                
                size_t nuevo_tam = 0;
                recv(fd_worker, &nuevo_tam, sizeof(size_t), MSG_WAITALL);

                if (file && tag) {
                    log_info(logger_storage, "Operación: TRUNCATE %s:%s -> %ld bytes", file, tag, nuevo_tam);
                    truncar_file_tag(file, tag, nuevo_tam, 0); // 0 porque no tenemos query_id
                    
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                if(file) free(file); 
                if(tag) free(tag);
                break;
            }

            case OP_TAG: {
                // Worker manda: [LFN][FILE_O] [LT][TAG_O] [LFN][FILE_D] [LT][TAG_D]
                char* f_orig = recibir_cadena_del_worker(fd_worker);
                char* t_orig = recibir_cadena_del_worker(fd_worker);
                char* f_dest = recibir_cadena_del_worker(fd_worker);
                char* t_dest = recibir_cadena_del_worker(fd_worker);

                if (f_orig && t_orig && f_dest && t_dest) {
                    log_info(logger_storage, "Operación: TAG %s:%s -> %s:%s", f_orig, t_orig, f_dest, t_dest);
                    
                    if (crear_tag(f_orig, t_orig, t_dest) == 0) {
                        int resp = RESP_OK;
                        send(fd_worker, &resp, sizeof(int), 0);
                    } else {
                        int resp = -1; // RESP_ERROR
                        send(fd_worker, &resp, sizeof(int), 0);
                    }
                }
                if(f_orig) free(f_orig); if(t_orig) free(t_orig);
                if(f_dest) free(f_dest); if(t_dest) free(t_dest);
                break;
            }

            case OP_DELETE: {
                char* file = recibir_cadena_del_worker(fd_worker);
                char* tag = recibir_cadena_del_worker(fd_worker);
                
                if (file && tag) {
                    log_info(logger_storage, "Operación: DELETE %s:%s", file, tag);
                    eliminar_tag(file, tag);
                    
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                if(file) free(file); if(tag) free(tag);
                break;
            }

            case OP_COMMIT: {
                char* file = recibir_cadena_del_worker(fd_worker);
                char* tag = recibir_cadena_del_worker(fd_worker);

                if (file && tag) {
                    log_info(logger_storage, "Operación: COMMIT %s:%s", file, tag);
                    if (marcar_commit(file, tag) == 0) {
                        int resp = RESP_OK;
                        send(fd_worker, &resp, sizeof(int), 0);
                    } else {
                        // Si falló, avisamos al Worker con un error
                        int resp = -1;
                        send(fd_worker, &resp, sizeof(int), 0);
                    }
                    
                }
                if(file) free(file); if(tag) free(tag);
                break;
            }

            // --- OPERACIONES DE PAGINACIÓN (Estas SÍ mandan Query ID) ---

            case OP_STORAGE_PEDIR_BLOQUE: {
                // Worker: [QUERY_ID] [NRO_PAG] [LEN_FILE] [FILE]
                
                int query_id = 0;
                int nro_pag = 0;
                recv(fd_worker, &query_id, sizeof(int), MSG_WAITALL);
                recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL);
                
                char* filetag = recibir_cadena_del_worker(fd_worker); // Recibe "File:Tag"

                if (filetag) {
                    log_info(logger_storage, "##%d - PEDIR BLOQUE %s Pagina: %d", query_id, filetag, nro_pag);
                    
                    // Separar File y Tag
                    char* file = strdup(filetag);
                    char* tag = strchr(file, ':');
                    
                    if(tag) {
                        *tag = '\0'; tag++; // Separar strings
                        
                        void* datos = leer_bloque_logico(file, tag, nro_pag);
                        if (datos) {
                            send(fd_worker, datos, block_size, 0); // Enviar bloque
                            free(datos);
                        } else {
                             // Si falla, enviar ceros
                             close(fd_worker);
                             free(file);
                             if(filetag) free(filetag);
                             return;
                        }
                    } else {
                         // Error de formato
                         close(fd_worker);
                         free(file);
                         if(filetag) free(filetag);
                         return;
                    }
                    free(file);
                }
                if(filetag) free(filetag);
                break;
            }

            case OP_STORAGE_ENVIAR_BLOQUE: {
                int query_id = 0;
                int nro_pag = 0;
                recv(fd_worker, &query_id, sizeof(int), MSG_WAITALL);
                recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL);
                
                char* filetag = recibir_cadena_del_worker(fd_worker);
                void* datos = malloc(block_size);
                recv(fd_worker, datos, block_size, MSG_WAITALL);

                if (filetag) {
                    log_info(logger_storage, "##%d - ENVIAR BLOQUE %s Pagina: %d", query_id, filetag, nro_pag);
                    
                    char* file = strdup(filetag);
                    char* tag = strchr(file, ':');
                    
                    if(tag) {
                        *tag = '\0'; tag++;
                        if (escribir_bloque_logico(file, tag, nro_pag, datos) != 0) {          
                            log_error(logger_storage, "Error crítico: Escritura rechazada en %s:%s", file, tag);
                            close(fd_worker);
                            free(file);
                            if(filetag) free(filetag);
                            free(datos);
                            return; 
                        }
                    }
                    free(file);
                }
                if(filetag) free(filetag);
                free(datos);
                break;
            }

            default:
                log_warning(logger_storage, "OpCode desconocido: %d", op);
                // Consumir algo para no loopar infinito si quedó basura?
                // En realidad, si el protocolo está bien, no deberíamos caer acá.
                break;
        }
    }
}

void* atender_cliente_hilo(void* arg) {
    t_worker_info* info = (t_worker_info*)arg;
    int fd = info->fd;
    int id = info->id;
    free(info);

    procesar_operacion_worker(fd);

    // LOG OBLIGATORIO DE DESCONEXIÓN
    pthread_mutex_lock(&mutex_workers_count);
    workers_connected--;
    log_info(logger_storage, "## Se desconecta el Worker %d - Cantidad de Workers: %d", 
             id, workers_connected);
    pthread_mutex_unlock(&mutex_workers_count);

    close(fd);
    return NULL;
}

