#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>

#include "../../utils/src/comunicacion.h"
#include "estructuras.h"

t_log* logger_worker;
t_config* config_worker;

int fd_storage;    
int fd_master;
t_list* leer_script_del_disco(char* nombre_archivo);
t_memoria_worker* administrador_memoria;
int retardo_memoria;
int block_size;
char* path_queries;

int* lru_tiempos = NULL;
int lru_contador = 0;
int abortar_query_actual = 0;

bool hay_mensaje_en_socket(int socket_fd);
void memoria_flush_all(int query_id);

void memoria_escribir_bytes(char* file_tag, int dir_logica, int tamanio, void* contenido, int query_id);
void* memoria_leer_bytes(char* file_tag, int dir_logica, int tamanio, int query_id);
void memoria_flush_file(char* file_tag, int query_id);
void memoria_invalidar_tabla(char* file_tag, int query_id);
void memoria_flush_all(int query_id); // Ya estaba declarada abajo, pero mejor ponela acá
void* leer_pagina_de_storage(char* file_tag, int nro_pagina, int query_id);
void escribir_pagina_en_storage(char* file_tag, int nro_pagina, void* datos, int query_id);
int ejecutar_algoritmo_reemplazo(int query_id, char* file_nuevo, char* tag_nuevo, int pag_nueva);

t_memoria_worker* inicializar_memoria(int tam_total, int tam_pag);
void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial);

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

    path_queries = config_get_string_value(config_worker, "PATH_QUERIES");
    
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

    //ID para que el Storage pueda loguear quién sos
    send(fd_storage, &id_worker, sizeof(int), 0);

    administrador_memoria = inicializar_memoria(tam_memoria, block_size);

    fd_master = crear_conexion(ip_master, port_master, logger_worker);
    if (fd_master <= 0) {
        log_error(logger_worker, "No se pudo conectar al Master");
        exit(1);
    }


    int tipo = 1;
    send(fd_master, &tipo, sizeof(int), 0);

    //int id_worker = config_get_int_value(config_worker, "ID_WORKER"); //SEGMENTATION FAULT DE CONFIG EN COMMONS
    send(fd_master, &id_worker, sizeof(int), 0);
    while (1) {
        op_code codigo = recibir_operacion(fd_master);
        if (codigo == -1) break; // Desconexión

        if (codigo != QUERY_INSTRUCCION) {
            // ... manejo de errores ...
            continue;
        }

        // 1. Recibimos el paquete del Master
        // (El Master ahora manda UN SOLO elemento en la lista: el nombre del archivo)
        t_list* paquete_datos = recibir_paquete(fd_master);
        
        // Extraemos el nombre del archivo (es el primer elemento)
        char* nombre_script = strdup((char*)list_get(paquete_datos, 0));
        
        // Limpiamos el paquete recibido porque ya copiamos el nombre
        list_destroy_and_destroy_elements(paquete_datos, free);

        // 2. Recibimos los metadatos (PC, PID, etc.)
        int prioridad, query_id, pc_inicial;
        recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
        recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);
        recv(fd_master, &pc_inicial, sizeof(int), MSG_WAITALL);

        // 3. ¡ACÁ ESTÁ EL CAMBIO! Leemos el archivo del disco local
        t_list* instrucciones = leer_script_del_disco(nombre_script);

        if (instrucciones != NULL) {
            // 4. Ejecutamos (Tu función actual ya sabe manejar la lista y el PC)
            ejecutar_instrucciones(instrucciones, fd_master, query_id, pc_inicial);
        } else {
            // Si falló la lectura, avisamos al Master para que no se quede esperando
            op_code resp = WORKER_FIN_OK; // O un código de error si tenés
            send(fd_master, &resp, sizeof(op_code), 0);
        }

        free(nombre_script);
    }
/*
    while (1) {
        op_code codigo = recibir_operacion(fd_master);

        if (codigo == -1) {
            log_error(logger_worker, "Master desconectado.");
            break;
        }

        if (codigo != QUERY_INSTRUCCION) {
            log_warning(logger_worker, "Se esperaba QUERY_INSTRUCCION. Llegó %d", codigo);
            continue;
        }

        t_list* instrucciones = recibir_paquete(fd_master);

        int prioridad, query_id, pc_inicial;
        recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
        recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);
        recv(fd_master, &pc_inicial, sizeof(int), MSG_WAITALL);

        ejecutar_instrucciones(instrucciones, fd_master, query_id, pc_inicial);
    }
*/
    terminar_programa(fd_master, logger_worker, config_worker);
    return 0;
}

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
        // Limpiamos el salto de linea del final (\n)
        if (leido > 0 && linea[leido - 1] == '\n') {
            linea[leido - 1] = '\0';
        }
        
        // Ignoramos líneas vacías
        if (strlen(linea) > 0) {
            list_add(instrucciones, strdup(linea));
        }
    }

    free(linea);
    fclose(archivo);
    
    log_info(logger_worker, "Script leído correctamente: %s (%d instrucciones)", path_completo, list_size(instrucciones));
    return instrucciones;
}

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial)
{
    abortar_query_actual = 0;
    log_info(logger_worker, "## Query %d: Se recibe la Query. El path de operaciones es: %s", query_id, path_queries);
    for (int pc = pc_inicial; pc < instrucciones->elements_count; pc++)
    {
        if (abortar_query_actual) {
            log_error(logger_worker, "Cortando ejecución de instrucciones por error previo.");
            
            op_code err = WORKER_ERROR; 
            send(socket_master, &err, sizeof(op_code), 0);
            
            break; 
        }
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

        if (strcmp(inst, "CREATE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            char* file = strtok(filetag, ":");
            char* tag  = strtok(NULL, ":");

            int lfn = strlen(file);
            int lt  = strlen(tag);

            int op = OP_CREATE;
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            recv(fd_storage, &resp, sizeof(int), 0);
            if (resp != RESP_OK){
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
            send(fd_storage, &ln, sizeof(int), 0);
            send(fd_storage, file, ln, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);
            send(fd_storage, &new_size, sizeof(size_t), 0);

            int resp;
            if (recv(fd_storage, &resp, sizeof(int), 0) <= 0 || resp != RESP_OK) {
                log_error(logger_worker, "TRUNCATE falló en Storage.");
                
                abortar_query_actual = 1;

                // AVISAR AL MASTER ANTES DE SALIR
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);

                break; // CORTAR EJECUCIÓN
            }
        }


        else if (strcmp(inst, "WRITE") == 0)
        {
            char* filetag = strtok(NULL, " ");
            char* dir_str = strtok(NULL, " ");

            if (!filetag || !dir_str) {
                log_error(logger_worker, "WRITE: Faltan argumentos");
                continue;
            }

            int dir = atoi(dir_str);

            char* contenido = strtok(NULL, "");

            if (contenido == NULL) {
                log_error(logger_worker, "WRITE: Contenido vacío/nulo");
                continue;
            }

            while (*contenido == ' ') {
                contenido++;
            }

            // Para que no escriba un enter invisible
            int len = strlen(contenido);
            if (len > 0 && contenido[len-1] == '\n') {
                contenido[len-1] = '\0';
                len--;
            }

            log_info(logger_worker, "DEBUG WRITE -> Voy a escribir: '%s' (Largo: %d)", contenido, len);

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
            memoria_flush_file(filetag, query_id);
            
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

            int op = OP_COMMIT; // <-- ¡Debes definir este op_code!
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            recv(fd_storage, &resp, sizeof(int), 0); // Esperar OK/ERROR
            if (resp != RESP_OK){
                log_error(logger_worker, "CREATE falló en Storage");
                abortar_query_actual = 1;
                
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                
                break;
                }
        }

        else if (strcmp(inst, "DELETE") == 0)
        {
            char* filetag = strtok(NULL, " ");

            // 1. Invalidar páginas de este file en la memoria interna
            memoria_invalidar_tabla(filetag, query_id);

            // 2. Enviar la orden de DELETE al Storage
            //    (Usamos el mismo protocolo que con CREATE)
            char filetag_copy[256];
            strcpy(filetag_copy, filetag);
            char* file = strtok(filetag_copy, ":");
            char* tag  = strtok(NULL, ":");

            int lfn = strlen(file);
            int lt  = strlen(tag);

            int op = OP_DELETE; // <-- ¡Debes definir este op_code!
            send(fd_storage, &op, sizeof(int), 0);
            send(fd_storage, &lfn, sizeof(int), 0);
            send(fd_storage, file, lfn, 0);
            send(fd_storage, &lt, sizeof(int), 0);
            send(fd_storage, tag, lt, 0);

            int resp;
            recv(fd_storage, &resp, sizeof(int), 0); // Esperar OK/ERROR
            if (resp != RESP_OK){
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

            // Parsear Origen
            char ft_origen_copy[256];
            strcpy(ft_origen_copy, filetag_origen);
            char* file_o = strtok(ft_origen_copy, ":");
            char* tag_o  = strtok(NULL, ":");
            int lfn_o = strlen(file_o);
            int lt_o  = strlen(tag_o);

            // Parsear Destino
            char ft_destino_copy[256];
            strcpy(ft_destino_copy, filetag_destino);
            char* file_d = strtok(ft_destino_copy, ":");
            char* tag_d  = strtok(NULL, ":");
            int lfn_d = strlen(file_d);
            int lt_d  = strlen(tag_d);
            
            int op = OP_TAG; // <-- ¡Debes definir este op_code!
            send(fd_storage, &op, sizeof(int), 0);

            // Enviar Origen
            send(fd_storage, &lfn_o, sizeof(int), 0);
            send(fd_storage, file_o, lfn_o, 0);
            send(fd_storage, &lt_o, sizeof(int), 0);
            send(fd_storage, tag_o, lt_o, 0);

            // Enviar Destino
            send(fd_storage, &lfn_d, sizeof(int), 0);
            send(fd_storage, file_d, lfn_d, 0);
            send(fd_storage, &lt_d, sizeof(int), 0);
            send(fd_storage, tag_d, lt_d, 0);

            int resp;
            recv(fd_storage, &resp, sizeof(int), 0); // Esperar OK/ERROR
             if (resp != RESP_OK){
                log_error(logger_worker, "TAG falló en Storage");
                abortar_query_actual = 1;
                
                op_code err = WORKER_ERROR;
                send(socket_master, &err, sizeof(op_code), 0);
                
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



bool hay_mensaje_en_socket(int socket_fd)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(socket_fd, &fds);

    struct timeval tv = {0,0};
    return select(socket_fd + 1, &fds, NULL, NULL, &tv) > 0;
}

// ==================================================================
//               DEFINICIÓN DE FUNCIONES HELPER
// ==================================================================

// ==================================================================
//         HELPERS DE LÓGICA DE TABLAS (¡MUY IMPORTANTES!)
// ==================================================================

// Busca una tabla de páginas por nombre
t_tabla_de_paginas* buscar_tabla_de_paginas(t_memoria_worker* admin, char* file_tag) {
    for (int i = 0; i < list_size(admin->lista_de_tablas_de_paginas); i++) {
        t_tabla_de_paginas* tabla = list_get(admin->lista_de_tablas_de_paginas, i);
        if (strcmp(tabla->file_tag, file_tag) == 0) {
            return tabla;
        }
    }
    return NULL; // No se encontró
}

// Crea una nueva tabla de páginas vacía
t_tabla_de_paginas* crear_tabla_de_paginas(t_memoria_worker* admin, char* file_tag) {
    t_tabla_de_paginas* nueva_tabla = malloc(sizeof(t_tabla_de_paginas));
    nueva_tabla->file_tag = strdup(file_tag);
    nueva_tabla->paginas = list_create();
    list_add(admin->lista_de_tablas_de_paginas, nueva_tabla);
    return nueva_tabla;
}

// Busca una página (PTE) dentro de una tabla
t_pagina* buscar_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina) {
    for (int i = 0; i < list_size(tabla->paginas); i++) {
        t_pagina* pagina = list_get(tabla->paginas, i);
        if (pagina->numero_pagina == numero_pagina) {
            return pagina;
        }
    }
    return NULL; // No se encontró
}

// Crea una nueva entrada de página (PTE) en una tabla
t_pagina* crear_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina) {
    t_pagina* nueva_pagina = malloc(sizeof(t_pagina));
    nueva_pagina->numero_pagina = numero_pagina;
    nueva_pagina->frame_donde_esta = -1; // No está en memoria
    nueva_pagina->bit_presencia = 0;
    nueva_pagina->bit_modificado = 0;
    nueva_pagina->bit_uso = 0;
    nueva_pagina->tabla_asociada = tabla; // Link de vuelta a la tabla
    list_add(tabla->paginas, nueva_pagina);
    return nueva_pagina;
}

// Busca un frame libre en la tabla de frames
int buscar_frame_libre(t_memoria_worker* admin) {
    for (int i = 0; i < admin->cant_frames_total; i++) {
        if (admin->tabla_de_frames[i].esta_libre) {
            return i;
        }
    }
    return -1; // No hay frames libres
}

// ==================================================================
//               INICIALIZACIÓN Y FLUSH
// ==================================================================

t_memoria_worker* inicializar_memoria(int tam_total, int tam_pag) {
    if (tam_pag <= 0) {
        log_error(logger_worker, "Error: Tamaño de página (block_size) no puede ser 0 o negativo.");
        return NULL;
    }

    t_memoria_worker* admin_memoria = malloc(sizeof(t_memoria_worker));
    if (admin_memoria == NULL) {
        log_error(logger_worker, "Error al alocar memoria para el struct t_memoria_worker.");
        return NULL;
    }

    // --- 1. El ÚNICO MALLOC para los datos ---
    admin_memoria->memoria_principal = malloc(tam_total);
    if (admin_memoria->memoria_principal == NULL) {
        log_error(logger_worker, "Error: malloc no pudo alocar %d bytes para la memoria principal.", tam_total);
        free(admin_memoria);
        return NULL;
    }
    memset(admin_memoria->memoria_principal, 0, tam_total);

    // --- 2. Configurar parámetros ---
    admin_memoria->tam_pagina = tam_pag;
    admin_memoria->cant_frames_total = tam_total / tam_pag;
    admin_memoria->puntero_clock = 0; // Para el algoritmo de reemplazo

    // --- 3. Inicializar la Tabla de Frames Físicos ---
    admin_memoria->tabla_de_frames = calloc(admin_memoria->cant_frames_total, sizeof(t_frame_info));
    if (admin_memoria->tabla_de_frames == NULL) {
        log_error(logger_worker, "Error: calloc no pudo alocar la tabla de frames.");
        free(admin_memoria->memoria_principal);
        free(admin_memoria);
        return NULL;
    }
    
    // Marcamos todos los frames como libres
    for (int i = 0; i < admin_memoria->cant_frames_total; i++) {
        admin_memoria->tabla_de_frames[i].esta_libre = true;
    }
    //INICIALIZACIÓN LRU ---
    // Creamos un array de ints del mismo tamaño que la cantidad de frames
    lru_tiempos = calloc(admin_memoria->cant_frames_total, sizeof(int));
    lru_contador = 0;

    // --- 4. Inicializar la Lista de Tablas de Páginas (Virtual) ---
    admin_memoria->lista_de_tablas_de_paginas = list_create();

    log_info(logger_worker, "Memoria interna inicializada: %d bytes, %d frames de %d bytes c/u.",
             tam_total, admin_memoria->cant_frames_total, tam_pag);

    return admin_memoria;
}

// Busca todas las páginas "sucias" (modificadas) y las envía al Storage
void memoria_flush_all(int query_id) {
    log_info(logger_worker, "Query %d: FLUSH implícito por desalojo/fin.", query_id);
    int tam_pag = administrador_memoria->tam_pagina;
    
    // 1. Recorremos TODAS las tablas de páginas
    for(int i = 0; i < list_size(administrador_memoria->lista_de_tablas_de_paginas); i++) {
        t_tabla_de_paginas* tabla = list_get(administrador_memoria->lista_de_tablas_de_paginas, i);
        
        // 2. Recorremos TODAS las páginas de esa tabla
        for(int j = 0; j < list_size(tabla->paginas); j++) {
            t_pagina* pagina = list_get(tabla->paginas, j);
            
            // 3. Si la página está en RAM y está "sucia" (modificada)
            if(pagina->bit_presencia && pagina->bit_modificado) {
                log_warning(logger_worker, "Query %d: Flusheando página %d de %s (Frame %d)", 
                         query_id, pagina->numero_pagina, tabla->file_tag, pagina->frame_donde_esta);
                
                void* puntero_a_datos = administrador_memoria->memoria_principal + (pagina->frame_donde_esta * tam_pag);
                escribir_pagina_en_storage(tabla->file_tag, pagina->numero_pagina, puntero_a_datos, query_id);
                
                pagina->bit_modificado = false; // La marcamos como "limpia"
            }
        }
    }
}

// ==================================================================
//               LÓGICA DE MEMORIA VIRTUAL
// ==================================================================

t_pagina* obtener_pte_y_manejar_page_fault(char* file_tag_str, int numero_pagina, int query_id);
void atender_page_fault(t_pagina* pagina_pte, char* file_tag_str, int query_id);

void* memoria_leer_bytes(char* file_tag, int dir_logica, int tamanio, int query_id) {
    void* buffer = malloc(tamanio);
    int bytes_leidos = 0;
    int tam_pag = administrador_memoria->tam_pagina;

    while (bytes_leidos < tamanio) {
        int dir_actual = dir_logica + bytes_leidos;
        int nro_pagina = dir_actual / tam_pag;
        int desplazamiento = dir_actual % tam_pag;

        // 1. Obtener la Página (PTE) y manejar Page Fault si es necesario
        t_pagina* pagina = obtener_pte_y_manejar_page_fault(file_tag, nro_pagina, query_id);

        if (pagina == NULL || abortar_query_actual) {
            log_error(logger_worker, "Cancelando lectura de memoria por error previo.");
            free(buffer);
            return NULL; // Salimos antes de que explote el memcpy
        }
        
        // 2. Calcular cuánto leer de este frame
        int bytes_a_leer = tam_pag - desplazamiento;
        if (bytes_a_leer > (tamanio - bytes_leidos)) {
            bytes_a_leer = tamanio - bytes_leidos;
        }

        // 3. Calcular dirección física y leer
        int nro_frame = pagina->frame_donde_esta;
        void* dir_fisica = administrador_memoria->memoria_principal + (nro_frame * tam_pag) + desplazamiento;
        
        memcpy(buffer + bytes_leidos, dir_fisica, bytes_a_leer);
        // 4. Log de acceso
        char* valor_log = malloc(bytes_a_leer + 1);
        memcpy(valor_log, (char*)buffer + bytes_leidos, bytes_a_leer);
        valor_log[bytes_a_leer] = '\0';

        log_info(logger_worker, "Query %d: Acción: LEER - Dirección Física: %p - Valor: %s", query_id, dir_fisica, valor_log);

        bytes_leidos += bytes_a_leer;
        pagina->bit_uso = 1;
    }
    return buffer;
}

void memoria_escribir_bytes(char* file_tag, int dir_logica, int tamanio, void* contenido, int query_id) {
    int bytes_escritos = 0;
    int tam_pag = administrador_memoria->tam_pagina;

    while (bytes_escritos < tamanio) {
        int dir_actual = dir_logica + bytes_escritos;
        int nro_pagina = dir_actual / tam_pag;
        int desplazamiento = dir_actual % tam_pag;

        // 1. Obtener la Página (PTE) y manejar Page Fault si es necesario
        t_pagina* pagina = obtener_pte_y_manejar_page_fault(file_tag, nro_pagina, query_id);

        // 2. Calcular cuánto escribir en este frame
        int bytes_a_escribir = tam_pag - desplazamiento;
        if (bytes_a_escribir > (tamanio - bytes_escritos)) {
            bytes_a_escribir = tamanio - bytes_escritos;
        }

        // 3. Calcular dirección física y escribir
        int nro_frame = pagina->frame_donde_esta;
        void* dir_fisica = administrador_memoria->memoria_principal + (nro_frame * tam_pag) + desplazamiento;
        
        memcpy(dir_fisica, contenido + bytes_escritos, bytes_a_escribir);
        
        // 4. Log de acceso
        char* valor_str = strndup((char*)contenido + bytes_escritos, bytes_a_escribir);
        log_info(logger_worker, "Query %d: Acción: ESCRIBIR - Dirección Física: %p - Valor: %s", query_id, dir_fisica, valor_str);
        free(valor_str);
        
        //Modificaciones bits
        bytes_escritos += bytes_a_escribir;
        pagina->bit_modificado = 1;
        pagina->bit_uso = 1;
    }
}

// ==================================================================
//               MANEJO DE PAGE FAULT Y REEMPLAZO
// ==================================================================

t_pagina* obtener_pte_y_manejar_page_fault(char* file_tag_str, int numero_pagina, int query_id) {
    // 1. Buscar la tabla de páginas para 'file_tag_str'
    t_tabla_de_paginas* tabla = buscar_tabla_de_paginas(administrador_memoria, file_tag_str);
    if (tabla == NULL) {
        tabla = crear_tabla_de_paginas(administrador_memoria, file_tag_str);
    }
    
    // 2. Buscar la página (PTE) en la tabla
    t_pagina* pagina = buscar_pagina_en_tabla(tabla, numero_pagina);
    if (pagina == NULL) {
        pagina = crear_pagina_en_tabla(tabla, numero_pagina);
    }
    
    // 3. Verificar si la página está en memoria (Bit de Presencia)
    if (!pagina->bit_presencia) {
        // ¡PAGE FAULT!
        char* temp = strdup(file_tag_str);
        char* f_log = strtok(temp, ":");
        char* t_log = strtok(NULL, ":");

        log_info(logger_worker, "Query %d: Memoria Miss - File: %s - Tag: %s - Pagina: %d", query_id, f_log, t_log, numero_pagina);

        free(temp);

        atender_page_fault(pagina, file_tag_str, query_id);
        
        if (abortar_query_actual) {
            return NULL; 
        }
    }
    
    // 4. APLICAR RETARDO DE MEMORIA (por cada acceso)
    log_info(logger_worker, "Query %d: Acceso a Memoria Interna. Aplicando retardo %d ms.", query_id, retardo_memoria);
    usleep(retardo_memoria * 1000); 

    // 5. Actualizar bits para LRU/CLOCK
    pagina->bit_uso = 1; 
    //Actualizamos el tiempo del frame donde está la página
    int frame = pagina->frame_donde_esta;
    lru_tiempos[frame] = ++lru_contador;
    
    return pagina;
}

void atender_page_fault(t_pagina* pagina_pte, char* file_tag_str, int query_id) {
    
    //Solo para el LOG:
    char* temp_str = strdup(file_tag_str);
    char* file_log = strtok(temp_str, ":");
    char* tag_log = strtok(NULL, ":");
    
    // 1. Buscar un frame libre
    int frame_libre = buscar_frame_libre(administrador_memoria);
    
    if (frame_libre == -1) {
        // 2. No hay libres -> Ejecutar algoritmo de reemplazo
        log_warning(logger_worker, "Query %d: Memoria llena. Buscando víctima para reemplazo.", query_id);
        frame_libre = ejecutar_algoritmo_reemplazo(query_id, file_log, tag_log, pagina_pte->numero_pagina);
    }
    
    // 3. Traer la página del Storage
    void* datos_del_storage = leer_pagina_de_storage(file_tag_str, pagina_pte->numero_pagina, query_id);
    if (abortar_query_actual || datos_del_storage == NULL) {return;}
    
    // 4. Cargar los datos en el frame de memoria
    void* direccion_frame = administrador_memoria->memoria_principal + (frame_libre * administrador_memoria->tam_pagina);
    memcpy(direccion_frame, datos_del_storage, administrador_memoria->tam_pagina);
    
    // 5. Actualizar la metadata del frame y la PTE
    administrador_memoria->tabla_de_frames[frame_libre].esta_libre = false;
    administrador_memoria->tabla_de_frames[frame_libre].pagina_asignada = pagina_pte;
    
    pagina_pte->bit_presencia = 1;
    pagina_pte->bit_modificado = 0; // Acaba de cargarse, no está modificada
    pagina_pte->bit_uso = 1;        // Se acaba de usar
    pagina_pte->frame_donde_esta = frame_libre;
    
    log_info(logger_worker, "Query %d: Se asigna el Marco: %d a la Página: %d perteneciente al - File: %s - Tag: %s", 
             query_id, frame_libre, pagina_pte->numero_pagina, file_log, tag_log);
             
    log_info(logger_worker, "Query %d: - Memoria Add - File: %s - Tag: %s - Pagina: %d - Marco: %d", 
             query_id, file_log, tag_log, pagina_pte->numero_pagina, frame_libre);
    
    free(datos_del_storage);
    free(temp_str);
}

int ejecutar_algoritmo_reemplazo(int query_id, char* file_nuevo, char* tag_nuevo, int pag_nueva){
    char* algoritmo = config_get_string_value(config_worker, "ALGORITMO_REEMPLAZO");
    int frame_victima = -1;

    // --- IMPLEMENTACIÓN DE CLOCK-M ---
    if (strcmp(algoritmo, "CLOCK-M") == 0) {
        while (frame_victima == -1) {
            // 1. Avanzar puntero (circular)
            int idx = administrador_memoria->puntero_clock;
            
            t_pagina* pagina_candidata = administrador_memoria->tabla_de_frames[idx].pagina_asignada;

            // 2. Chequear (Uso, Modificado)
            if (pagina_candidata->bit_uso == 0 && pagina_candidata->bit_modificado == 0) {
                // (0, 0) -> Víctima perfecta
                frame_victima = idx;
            } else if (pagina_candidata->bit_uso == 0 && pagina_candidata->bit_modificado == 1) {
                // (0, 1) -> Candidata, pero hay que escribirla. Seguimos buscando (0,0).
                // (Guardamos esta como posible víctima si no encontramos una mejor)
                if (frame_victima == -1) {
                    frame_victima = idx; // Es una candidata temporal
                }
            } else if (pagina_candidata->bit_uso == 1) {
            
                pagina_candidata->bit_uso = 0;
            }
            
           
             administrador_memoria->puntero_clock = (idx + 1) % administrador_memoria->cant_frames_total;
             
             
             if (frame_victima == idx && pagina_candidata->bit_uso == 0 && pagina_candidata->bit_modificado == 1) {
                 break; 
             }
             if (frame_victima != -1 && pagina_candidata->bit_uso == 0 && pagina_candidata->bit_modificado == 0) {
                 break; 
             }
        }
    } 
   
    else if (strcmp(algoritmo, "LRU") == 0) {
        
        // Buscamos el frame con el valor de lru_tiempos MÁS CHICO (el más antiguo)
        int tiempo_mas_viejo = -1;
        
        for (int i = 0; i < administrador_memoria->cant_frames_total; i++) {
            // Solo revisamos frames ocupados (aunque en teoría están todos llenos si entramos acá)
            if (!administrador_memoria->tabla_de_frames[i].esta_libre) {
                
                // Si es el primero que revisamos o encontramos uno más viejo
                if (frame_victima == -1 || lru_tiempos[i] < tiempo_mas_viejo) {
                    tiempo_mas_viejo = lru_tiempos[i];
                    frame_victima = i;
                }
            }
        }
        log_info(logger_worker, "LRU: Seleccionado Frame %d (Tiempo: %d)", frame_victima, tiempo_mas_viejo);
    }

    t_pagina* pagina_victima = administrador_memoria->tabla_de_frames[frame_victima].pagina_asignada;
    
    char* temp_victima = strdup(pagina_victima->tabla_asociada->file_tag);
    char* file_viejo = strtok(temp_victima, ":");
    char* tag_viejo = strtok(NULL, ":");

    if (pagina_victima->bit_modificado) {
        log_info(logger_worker, "## Query %d: Se reemplaza la página %s:%s/%d por la %s:%s/%d",
             query_id, file_viejo, tag_viejo, pagina_victima->numero_pagina,
             file_nuevo, tag_nuevo, pag_nueva);
        
        escribir_pagina_en_storage(
            pagina_victima->tabla_asociada->file_tag, 
            pagina_victima->numero_pagina, 
            administrador_memoria->memoria_principal + (frame_victima * administrador_memoria->tam_pagina),
            query_id
        );
    }
    

    log_info(logger_worker, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s", 
             query_id, frame_victima, file_viejo, tag_viejo);

    pagina_victima->bit_presencia = 0;
    pagina_victima->bit_modificado = 0;
    pagina_victima->bit_uso = 0;
    
    administrador_memoria->tabla_de_frames[frame_victima].esta_libre = true;
    
    return frame_victima;
}


void* leer_pagina_de_storage(char* file_tag, int nro_pagina, int query_id) {
    
    op_code op = OP_STORAGE_PEDIR_BLOQUE;
    send(fd_storage, &op, sizeof(op_code), 0);
    send(fd_storage, &query_id, sizeof(int), 0);
    send(fd_storage, &nro_pagina, sizeof(int), 0);

    int len = strlen(file_tag) + 1;
    send(fd_storage, &len, sizeof(int), 0);
    send(fd_storage, file_tag, len, 0);

    
    void* datos = malloc(block_size);

    int bytes_recibidos = recv(fd_storage, datos, block_size, MSG_WAITALL);
    if (bytes_recibidos <= 0) {
        log_error(logger_worker, "Error crítico Storage.");
        free(datos);
        abortar_query_actual = 1;
        return NULL;
    }

    return datos;
}

void escribir_pagina_en_storage(char* file_tag, int nro_pagina, void* datos, int query_id) {
  
    op_code op = OP_STORAGE_ENVIAR_BLOQUE;
    send(fd_storage, &op, sizeof(op_code), 0);
    send(fd_storage, &query_id, sizeof(int), 0);
    send(fd_storage, &nro_pagina, sizeof(int), 0);
    
    int len = strlen(file_tag) + 1;
    send(fd_storage, &len, sizeof(int), 0);
    send(fd_storage, file_tag, len, 0);
    
    send(fd_storage, datos, block_size, 0); 
    
}

void memoria_flush_file(char* file_tag, int query_id) {
    t_tabla_de_paginas* tabla = buscar_tabla_de_paginas(administrador_memoria, file_tag);
    if (tabla == NULL) return; 

    log_info(logger_worker, "Query %d: FLUSH de %s", query_id, file_tag);

    for(int j = 0; j < list_size(tabla->paginas); j++) {
        t_pagina* pagina = list_get(tabla->paginas, j);
        
        if(pagina->bit_presencia && pagina->bit_modificado) {
            log_warning(logger_worker, "Query %d: Flusheando página %d de %s (Frame %d)", 
                     query_id, pagina->numero_pagina, tabla->file_tag, pagina->frame_donde_esta);
            
            void* puntero_a_datos = administrador_memoria->memoria_principal + (pagina->frame_donde_esta * administrador_memoria->tam_pagina);
            escribir_pagina_en_storage(tabla->file_tag, pagina->numero_pagina, puntero_a_datos, query_id);
            
            pagina->bit_modificado = false;
        }
    }
}

void memoria_invalidar_tabla(char* file_tag, int query_id) {
    t_tabla_de_paginas* tabla = buscar_tabla_de_paginas(administrador_memoria, file_tag);
    if (tabla == NULL) return;

    log_info(logger_worker, "Query %d: Invalidando páginas en memoria de %s (por DELETE)", query_id, file_tag);

    for(int j = 0; j < list_size(tabla->paginas); j++) {
        t_pagina* pagina = list_get(tabla->paginas, j);
        
        if(pagina->bit_presencia) {
            int frame = pagina->frame_donde_esta;
            
            administrador_memoria->tabla_de_frames[frame].esta_libre = true;
            administrador_memoria->tabla_de_frames[frame].pagina_asignada = NULL;
            
            pagina->bit_presencia = 0;
            pagina->bit_modificado = 0;
            pagina->bit_uso = 0;
            pagina->frame_donde_esta = -1;
        }
    }
    
}