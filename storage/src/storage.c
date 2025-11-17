// storage/src/storage.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../utils/src/comunicacion.h" 
#include "storage_fs.h"
#include <commons/config.h>
#include <commons/log.h>

t_log* logger_storage;
t_config* config_storage;
char* punto_montaje;
int block_size;

static int server_fd = -1;

void procesar_operacion_worker(int fd_worker);

int main(int argc, char* argv[])
{
    logger_storage = iniciar_logger("Storage.log", "STORAGE", 1, LOG_LEVEL_INFO);
    config_storage = iniciar_config("storage.config");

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

        procesar_operacion_worker(fd_worker);

        close(fd_worker);
        log_info(logger_storage, "Worker desconectado (fd=%d).", fd_worker);
    }


    config_destroy(config_storage);
    log_destroy(logger_storage);
    close(server_fd);
    return 0;
}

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
            case OP_STORAGE_CREATE: {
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

            case OP_STORAGE_TRUNCATE: {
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

            case OP_STORAGE_TAG: {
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

            case OP_STORAGE_DELETE: {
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

            case OP_STORAGE_COMMIT: {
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
