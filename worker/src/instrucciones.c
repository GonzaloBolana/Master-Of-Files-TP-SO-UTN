#include "worker.h"

t_list* leer_script_del_disco(char* nombre_archivo) {
    char path_completo[512];
    snprintf(path_completo, sizeof(path_completo), "%s/%s", path_queries, nombre_archivo);

    FILE* archivo = fopen(path_completo, "r");
    if (archivo == NULL) {
        log_error(logger_worker, "No se pudo abrir el script: %s", path_completo);
        return NULL;
    }

    t_list* instrucciones = list_create();
    char* linea = NULL;
    size_t len = 0;
    ssize_t leido;

    while ((leido = getline(&linea, &len, archivo)) != -1) {
        if (leido > 0 && linea[leido - 1] == '\n') {
            linea[leido - 1] = '\0';
        }
        if (strlen(linea) > 0) {
            list_add(instrucciones, strdup(linea));
        }
    }

    free(linea);
    fclose(archivo);
    
    log_info(logger_worker, "Script leído correctamente: %s (%d instrucciones)", path_completo, list_size(instrucciones));
    return instrucciones;
}

bool hay_mensaje_en_socket(int socket_fd)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(socket_fd, &fds);
    struct timeval tv = {0,0};
    return select(socket_fd + 1, &fds, NULL, NULL, &tv) > 0;
}

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial)
{
    abortar_query_actual = 0;
    log_info(logger_worker, "## Query %d: Se recibe la Query. El path de operaciones es: %s", query_id, path_queries);

    for (int pc = pc_inicial; pc < instrucciones->elements_count; pc++)
    {
        // 1. Chequeo de Error Fatal previo
        if (abortar_query_actual) {
            log_error(logger_worker, "Cortando ejecución de instrucciones por error previo.");
            op_code err = WORKER_ERROR; 
            send(socket_master, &err, sizeof(op_code), 0);
            break; 
        }

        // 2. Chequeo de Desalojo (Interrupción)
        if (hay_mensaje_en_socket(socket_master)) {
            op_code opcode;
            recv(socket_master, &opcode, sizeof(op_code), 0);

            if (opcode == MASTER_DESALOJAR) {
                log_info(logger_worker, "## Query %d: Desalojada por pedido del Master", query_id);
                memoria_flush_all(query_id);
                op_code r = WORKER_DESALOJADO_PC;
                send(socket_master, &r, sizeof(op_code), 0);
                send(socket_master, &pc, sizeof(int), 0);
                return;
            }
        }

        char* linea = list_get(instrucciones, pc);
        log_info(logger_worker, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, linea);

        char buffer[256];
        strcpy(buffer, linea);
        char* inst = strtok(buffer, " ");

        // --- PARSEO DE INSTRUCCIONES ---

        if (strcmp(inst, "CREATE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            char* file = strtok(filetag, ":");
            char* tag  = strtok(NULL, ":");
            int lfn = strlen(file);
            int lt  = strlen(tag);

            int op = OP_CREATE;
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &query_id, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            if (recv(fd_storage, &resp, sizeof(int), 0) <= 0 || resp != RESP_OK) {
                log_error(logger_worker, "CREATE falló en Storage");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                break;
            }
        }
        else if (strcmp(inst, "TRUNCATE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            size_t new_size = atoi(strtok(NULL, " "));
            char* file = strtok(filetag, ":");
            char* tag  = strtok(NULL, ":");
            int ln = strlen(file);
            int lt = strlen(tag);

            int op = OP_TRUNCATE;
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &query_id, sizeof(int), 0);
            send(fd_storage, &ln, sizeof(int), 0);
            send(fd_storage, file, ln, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);
            send(fd_storage, &new_size, sizeof(size_t), 0);

            int resp;
            if (recv(fd_storage, &resp, sizeof(int), 0) <= 0 || resp != RESP_OK) {
                log_error(logger_worker, "TRUNCATE falló en Storage.");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                break; 
            }
        }
        else if (strcmp(inst, "WRITE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            char* dir_str = strtok(NULL, " ");
            if (!filetag || !dir_str) {
                log_error(logger_worker, "WRITE: Faltan argumentos"); continue;
            }
            int dir = atoi(dir_str);
            char* contenido = strtok(NULL, "");
            if (contenido == NULL) {
                log_error(logger_worker, "WRITE: Contenido vacío/nulo"); continue;
            }
            while (*contenido == ' ') contenido++;
            int len = strlen(contenido);
            if (len > 0 && contenido[len-1] == '\n') {
                contenido[len-1] = '\0';
                len--;
            }
            
            memoria_escribir_bytes(filetag, dir, len + 1, contenido, query_id);
        }
        else if (strcmp(inst, "READ") == 0)
        {
            char* filetag = strtok(NULL, " ");
            int dir = atoi(strtok(NULL, " "));
            int size = atoi(strtok(NULL, " "));

            void* data = memoria_leer_bytes(filetag, dir, size, query_id);
            
            if (data == NULL) {
                log_error(logger_worker, "Falló lectura (Data NULL). Avisando al Master.");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR; 
                send(socket_master, &err, sizeof(op_code), 0);
                break;
            }
            
            op_code r = WORKER_DATO_LECTURA;
            send(socket_master, &r, sizeof(op_code), 0);
            enviar_mensaje(data, socket_master);
            free(data);
        }
        else if (strcmp(inst, "FLUSH") == 0)
        {
            char* filetag = strtok(NULL, " ");
            if (memoria_flush_file(filetag, query_id) != 0) {
                log_error(logger_worker, "FLUSH falló (Storage error/commited).");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR; 
                send(socket_master, &err, sizeof(op_code), 0);
                break;
            }
        }
        else if (strcmp(inst, "COMMIT") == 0)
        {
            char* filetag = strtok(NULL, " ");
            memoria_flush_file(filetag, query_id); 

            char filetag_copy[256]; 
            strcpy(filetag_copy, filetag);
            char* file = strtok(filetag_copy, ":");
            char* tag  = strtok(NULL, ":");
            int lfn = strlen(file);
            int lt  = strlen(tag);

            int op = OP_COMMIT;
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &query_id, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            if (recv(fd_storage, &resp, sizeof(int), 0) <= 0 || resp != RESP_OK) {
                log_error(logger_worker, "COMMIT falló en Storage");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                break;
            }
        }
        else if (strcmp(inst, "DELETE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            memoria_invalidar_tabla(filetag, query_id);

            char filetag_copy[256];
            strcpy(filetag_copy, filetag);
            char* file = strtok(filetag_copy, ":");
            char* tag  = strtok(NULL, ":");
            int lfn = strlen(file);
            int lt  = strlen(tag);

            int op = OP_DELETE; 
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &query_id, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            if (recv(fd_storage, &resp, sizeof(int), 0) <= 0 || resp != RESP_OK) {
                log_error(logger_worker, "DELETE falló en Storage");
                abortar_query_actual = 1;
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                break;
            }
        }
        else if (strcmp(inst, "TAG") == 0)
        {
            char* filetag_origen = strtok(NULL, " ");
            char* filetag_destino = strtok(NULL, " ");

            if (!filetag_origen || !filetag_destino) {
            log_error(logger_worker, "TAG: Faltan argumentos. Abortando.");
            abortar_query_actual = 1;
            op_code err = WORKER_ERROR;
            send(socket_master, &err, sizeof(op_code), 0);
            break; 
            }

            char ft_origen_copy[256];
            strncpy(ft_origen_copy, filetag_origen, sizeof(ft_origen_copy) - 1);
            ft_origen_copy[255] = '\0';
            
            char* file_o = strtok(ft_origen_copy, ":");
            char* tag_o  = strtok(NULL, ":");

            if (!file_o || !tag_o) {
            log_error(logger_worker, "TAG: Formato origen incorrecto (file:tag).");
            abortar_query_actual = 1;
            break; // Salimos sin matar el worker
            }

            int lfn_o = strlen(file_o);
            int lt_o  = strlen(tag_o);

            char ft_destino_copy[256];
            strncpy(ft_destino_copy, filetag_destino, sizeof(ft_destino_copy) - 1);
            ft_destino_copy[255] = '\0';

            char* file_d = strtok(ft_destino_copy, ":");
            char* tag_d  = strtok(NULL, ":");
            if (!file_d || !tag_d) {
            log_error(logger_worker, "TAG: Formato destino incorrecto (file:tag).");
            abortar_query_actual = 1;
            break;
            }
            
            int lfn_d = strlen(file_d);
            int lt_d  = strlen(tag_d);
            
            int op = OP_TAG; 
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &query_id, sizeof(int), 0);
            send(fd_storage, &lfn_o, sizeof(int), 0);
            send(fd_storage, file_o, lfn_o, 0);
            send(fd_storage, &lt_o, sizeof(int), 0);
            send(fd_storage, tag_o, lt_o, 0);
            send(fd_storage, &lfn_d, sizeof(int), 0);
            send(fd_storage, file_d, lfn_d, 0);
            send(fd_storage, &lt_d, sizeof(int), 0);
            send(fd_storage, tag_d, lt_d, 0);

            int resp = -1;
            if (recv(fd_storage, &resp, sizeof(int), MSG_WAITALL) <= 0) {
            log_error(logger_worker, "TAG: Storage desconectado o error de red.");
            abortar_query_actual = 1;
            break; 
            }
            if (resp != RESP_OK) {
            log_error(logger_worker, "TAG falló en Storage (Ya existe o Error interno).");
            abortar_query_actual = 1;
            op_code err = WORKER_ERROR;
            send(socket_master, &err, sizeof(op_code), MSG_NOSIGNAL);
            break;
            }
        }
        else if (strcmp(inst, "END") == 0)
        {
            log_info(logger_worker, "## Query %d: - Instrucción realizada: %s", query_id, linea);
            op_code r = WORKER_FIN_OK;
            send(socket_master, &r, sizeof(op_code), 0);
            break;
        }
    }

    list_destroy_and_destroy_elements(instrucciones, free);
}