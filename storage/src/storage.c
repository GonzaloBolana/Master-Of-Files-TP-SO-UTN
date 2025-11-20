#include "storage.h"

t_log* logger_storage;
t_config* config_storage;
t_bitarray* g_bitmap = NULL;
char* punto_montaje;
int block_size;
pthread_mutex_t mutex_bitmap;

static int server_fd = -1;

void* atender_cliente_hilo(void* socket_ptr);
void procesar_operacion_worker(int fd_worker);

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
    block_size = config_get_int_value(config_storage, "BLOCK_SIZE");
    char* puerto = config_get_string_value(config_storage, "PUERTO_ESCUCHA");

    if (!punto_montaje || block_size <= 0 || !puerto) {
        log_error(logger_storage, "Config incompleta: PUNTO_MONTAJE/BLOCK_SIZE/PUERTO_ESCUCHA obligatorios");
        return EXIT_FAILURE;
    }
    
    pthread_mutex_init(&mutex_bitmap, NULL);
    storage_fs_init(punto_montaje, block_size, logger_storage);

    server_fd = iniciar_servidor(puerto, logger_storage);
    if (server_fd == -1) {
        log_error(logger_storage, "No se pudo iniciar servidor en puerto %s", puerto);
        return EXIT_FAILURE;
    }

    log_info(logger_storage, "## STORAGE inicializado - Puerto: %s - BLOCK_SIZE: %d - PUNTO_MONTAJE: %s",
             puerto, block_size, punto_montaje);

    while (1) {
        int fd_worker = esperar_cliente(server_fd, logger_storage);
        if (fd_worker < 0) {
            log_error(logger_storage, "Error aceptando cliente");
            continue;
        }
        if (send(fd_worker, &block_size, sizeof(int), 0) <= 0) {
            log_error(logger_storage, "Error en handshake block_size con worker");
            close(fd_worker);
            continue;
        }

        log_info(logger_storage, "Worker conectado (fd=%d). Se envió BLOCK_SIZE=%d", fd_worker, block_size);
        
        pthread_t thread_id;
        int* fd_ptr = malloc(sizeof(int)); // Memoria dinámica para pasar el FD
        *fd_ptr = fd_worker;

        if (pthread_create(&thread_id, NULL, atender_cliente_hilo, fd_ptr) != 0) {
            log_error(logger_storage, "Error al crear hilo para worker");
            free(fd_ptr);
            close(fd_worker);
            continue;
        }
        //procesar_operacion_worker(fd_worker);

        //close(fd_worker);
        log_info(logger_storage, "Worker desconectado (fd=%d).", fd_worker);
    }


    config_destroy(config_storage);
    log_destroy(logger_storage);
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
                    crear_file_tag(file, tag);
                    
                    int resp = RESP_OK; 
                    send(fd_worker, &resp, sizeof(int), 0);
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
                    crear_tag(f_orig, t_orig, t_dest); // Asumiendo que crear_tag maneja el destino correctamente
                    
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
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
                    marcar_commit(file, tag);
                    
                    int resp = RESP_OK;
                    send(fd_worker, &resp, sizeof(int), 0);
                }
                if(file) free(file); if(tag) free(tag);
                break;
            }

            // --- OPERACIONES DE PAGINACIÓN (Estas SÍ mandan Query ID) ---

            case OP_STORAGE_PEDIR_BLOQUE: {
                // Worker: [QUERY_ID] [NRO_PAG] [LEN_FILE] [FILE]
                // (Tu worker actual parece enviar "File:Tag" todo junto o separado?
                //  Revisando tu worker: 'leer_pagina_de_storage' manda:
                //  OP, QUERY_ID, NRO_PAG, LEN, FILE_TAG)
                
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
                             void* vacio = calloc(1, block_size);
                             send(fd_worker, vacio, block_size, 0);
                             free(vacio);
                        }
                    } else {
                         // Error de formato
                         void* vacio = calloc(1, block_size);
                         send(fd_worker, vacio, block_size, 0);
                         free(vacio);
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
                        escribir_bloque_logico(file, tag, nro_pag, datos);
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

void* atender_cliente_hilo(void* socket_ptr) {
    int fd_worker = *(int*)socket_ptr;
    free(socket_ptr); // Liberamos la memoria del puntero

    // Llamamos a tu lógica de siempre
    procesar_operacion_worker(fd_worker);

    // Cuando termina el while(1) de procesar, cerramos y salimos
    close(fd_worker);
    log_info(logger_storage, "Worker desconectado (fd=%d).", fd_worker);
    return NULL;
}
/*
void procesar_operacion_worker(int fd_worker)
{
    while (1) {
        op_code op = recibir_operacion(fd_worker);
        if (op == -1) {
            // socket cerrado o error
            return;
        }

        int query_id = 0;
 
        if (recv(fd_worker, &query_id, sizeof(int), MSG_WAITALL) <= 0) {
            log_warning(logger_storage, "Query id no recibido. Cortando conexión.");
            return;
        }

        switch (op) {
            case OP_CREATE: {
                char* filetag = recibir_mensaje(fd_worker, logger_storage);
                if (!filetag) break;
                log_info(logger_storage, "##%d - CREATE %s", query_id, filetag);
                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) {
                    log_error(logger_storage, "Formato inválido en CREATE: %s", filetag);
                } else {
                    *tag = 0; tag++;
                    crear_file_tag(file, tag);
                }
                free(file);
                free(filetag);
                break;
            }

            case OP_TRUNCATE: {
                char* filetag = recibir_mensaje(fd_worker, logger_storage);
                if (!filetag) break;
                int nuevo_tam = 0;
                recv(fd_worker, &nuevo_tam, sizeof(int), MSG_WAITALL);
                log_info(logger_storage, "##%d - TRUNCATE %s -> %d bytes", query_id, filetag, nuevo_tam);
                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) log_error(logger_storage, "Formato inválido en TRUNCATE: %s", filetag);
                else { *tag = 0; tag++; truncar_file_tag(file, tag, (size_t)nuevo_tam, query_id); }
                free(file); free(filetag);
                break;
            }

            case OP_TAG: {
                char* origen = recibir_mensaje(fd_worker, logger_storage);
                char* destino = recibir_mensaje(fd_worker, logger_storage);
                if (!origen || !destino) { free(origen); free(destino); break; }
                log_info(logger_storage, "##%d - TAG %s -> %s", query_id, origen, destino);
                char* f1 = strdup(origen);
                char* t1 = strchr(f1, ':');
                char* f2 = strdup(destino);
                char* t2 = strchr(f2, ':');
                if (!t1 || !t2) { log_error(logger_storage, "Formato inválido en TAG"); }
                else {
                    *t1 = 0; t1++;
                    *t2 = 0; t2++;
                    crear_tag(f1, t1, t2);
                }
                free(f1); free(f2); free(origen); free(destino);
                break;
            }

            case OP_DELETE: {
                char* filetag = recibir_mensaje(fd_worker, logger_storage);
                if (!filetag) break;
                log_info(logger_storage, "##%d - DELETE %s", query_id, filetag);
                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) log_error(logger_storage, "Formato inválido en DELETE: %s", filetag);
                else { *tag = 0; tag++; eliminar_tag(file, tag); }
                free(file); free(filetag);
                break;
            }

            case OP_COMMIT: {
                char* filetag = recibir_mensaje(fd_worker, logger_storage);
                if (!filetag) break;
                log_info(logger_storage, "##%d - COMMIT %s", query_id, filetag);
                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) log_error(logger_storage, "Formato inválido en COMMIT: %s", filetag);
                else { *tag = 0; tag++; marcar_commit(file, tag); }
                free(file); free(filetag);
                break;
            }

            case OP_STORAGE_PEDIR_BLOQUE: {
                int nro_pag = -1;
                int len = 0;
                recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL);
                recv(fd_worker, &len, sizeof(int), MSG_WAITALL);
                if (len <= 0) { log_error(logger_storage, "Len filetag inválido"); break; }
                char* filetag = malloc(len);
                recv(fd_worker, filetag, len, MSG_WAITALL);
                log_info(logger_storage, "##%d - PEDIR BLOQUE %s pagina %d", query_id, filetag, nro_pag);

                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) {
                    log_error(logger_storage, "Formato inválido en PEDIR_BLOQUE: %s", filetag);
                   
                    char* zeros = calloc(1, block_size);
                    send(fd_worker, zeros, block_size, 0);
                    free(zeros);
                } else {
                    *tag = 0; tag++;
                    void* datos = leer_bloque_logico(file, tag, nro_pag);
                    if (!datos) {
                        char* zeros = calloc(1, block_size);
                        send(fd_worker, zeros, block_size, 0);
                        free(zeros);
                    } else {
                        send(fd_worker, datos, block_size, 0);
                        free(datos);
                    }
                }
                free(file); free(filetag);
                break;
            }

            case OP_STORAGE_ENVIAR_BLOQUE: {
                int nro_pag = -1;
                int len = 0;
                recv(fd_worker, &nro_pag, sizeof(int), MSG_WAITALL);
                recv(fd_worker, &len, sizeof(int), MSG_WAITALL);
                if (len <= 0) { log_error(logger_storage, "Len filetag inválido en ENVIAR_BLOQUE"); break; }
                char* filetag = malloc(len);
                recv(fd_worker, filetag, len, MSG_WAITALL);
                void* datos = malloc(block_size);
                recv(fd_worker, datos, block_size, MSG_WAITALL);
                log_info(logger_storage, "##%d - ENVIAR BLOQUE %s pagina %d", query_id, filetag, nro_pag);

                char* file = strdup(filetag);
                char* tag = strchr(file, ':');
                if (!tag) {
                    log_error(logger_storage, "Formato inválido en ENVIAR_BLOQUE: %s", filetag);
                } else {
                    *tag = 0; tag++;
                    escribir_bloque_logico(file, tag, nro_pag, datos);
                }
                free(file); free(filetag); free(datos);
                break;
            }

            default:
                log_warning(logger_storage, "OpCode desconocido: %d", op);
                break;
        } 
    } 
}
*/