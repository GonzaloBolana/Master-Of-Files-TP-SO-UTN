#include "worker.h"

t_memoria_worker* administrador_memoria = NULL;
int* lru_tiempos = NULL;
int lru_contador = 0;

// ==================================================================
//                  HELPERS DE TABLAS DE PÁGINAS
// ==================================================================

t_tabla_de_paginas* buscar_tabla_de_paginas(t_memoria_worker* admin, char* file_tag) {
    for (int i = 0; i < list_size(admin->lista_de_tablas_de_paginas); i++) {
        t_tabla_de_paginas* tabla = list_get(admin->lista_de_tablas_de_paginas, i);
        if (strcmp(tabla->file_tag, file_tag) == 0) {
            return tabla;
        }
    }
    return NULL;
}

t_tabla_de_paginas* crear_tabla_de_paginas(t_memoria_worker* admin, char* file_tag) {
    t_tabla_de_paginas* nueva_tabla = malloc(sizeof(t_tabla_de_paginas));
    nueva_tabla->file_tag = strdup(file_tag);
    nueva_tabla->paginas = list_create();
    list_add(admin->lista_de_tablas_de_paginas, nueva_tabla);
    return nueva_tabla;
}

t_pagina* buscar_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina) {
    for (int i = 0; i < list_size(tabla->paginas); i++) {
        t_pagina* pagina = list_get(tabla->paginas, i);
        if (pagina->numero_pagina == numero_pagina) {
            return pagina;
        }
    }
    return NULL;
}

t_pagina* crear_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina) {
    t_pagina* nueva_pagina = malloc(sizeof(t_pagina));
    nueva_pagina->numero_pagina = numero_pagina;
    nueva_pagina->frame_donde_esta = -1; 
    nueva_pagina->bit_presencia = 0;
    nueva_pagina->bit_modificado = 0;
    nueva_pagina->bit_uso = 0;
    nueva_pagina->tabla_asociada = tabla; 
    list_add(tabla->paginas, nueva_pagina);
    return nueva_pagina;
}

int buscar_frame_libre(t_memoria_worker* admin) {
    for (int i = 0; i < admin->cant_frames_total; i++) {
        if (admin->tabla_de_frames[i].esta_libre) {
            return i;
        }
    }
    return -1; 
}

// ==================================================================
//               INICIALIZACIÓN Y FLUSH
// ==================================================================
t_memoria_worker* inicializar_memoria(int tam_total, int tam_pag) {
    if (tam_pag <= 0) {
        log_error(logger_worker, "Error: Tamaño de página no puede ser 0 o negativo.");
        return NULL;
    }

    t_memoria_worker* admin_memoria = malloc(sizeof(t_memoria_worker));
    if (admin_memoria == NULL) return NULL;

    // 1. Malloc memoria principal
    admin_memoria->memoria_principal = malloc(tam_total);
    if (admin_memoria->memoria_principal == NULL) {
        free(admin_memoria);
        return NULL;
    }
    memset(admin_memoria->memoria_principal, 0, tam_total);

    // 2. Configurar parámetros
    admin_memoria->tam_pagina = tam_pag;
    admin_memoria->cant_frames_total = tam_total / tam_pag;
    admin_memoria->puntero_clock = 0;

    // 3. Tabla de Frames
    admin_memoria->tabla_de_frames = calloc(admin_memoria->cant_frames_total, sizeof(t_frame_info));
    for (int i = 0; i < admin_memoria->cant_frames_total; i++) {
        admin_memoria->tabla_de_frames[i].esta_libre = true;
    }

    // Inicialización LRU
    lru_tiempos = calloc(admin_memoria->cant_frames_total, sizeof(int));
    lru_contador = 0;

    // 4. Lista de Tablas de Páginas
    admin_memoria->lista_de_tablas_de_paginas = list_create();

    log_info(logger_worker, "Memoria interna inicializada: %d bytes, %d frames de %d bytes c/u.",
             tam_total, admin_memoria->cant_frames_total, tam_pag);

    return admin_memoria;
}

void memoria_flush_all(int query_id) {
    log_info(logger_worker, "Query %d: FLUSH implícito por desalojo/fin.", query_id);
    int tam_pag = administrador_memoria->tam_pagina;

    //Recorremos TODAS las tablas de páginas
    for(int i = 0; i < list_size(administrador_memoria->lista_de_tablas_de_paginas); i++) {
        t_tabla_de_paginas* tabla = list_get(administrador_memoria->lista_de_tablas_de_paginas, i);
        
        //Recorremos TODAS las páginas de esa tabla
        for(int j = 0; j < list_size(tabla->paginas); j++) {
            t_pagina* pagina = list_get(tabla->paginas, j);

            //Si la página está en RAM y está "sucia" (modificada)
            if(pagina->bit_presencia && pagina->bit_modificado) {
                log_warning(logger_worker, "Query %d: Flusheando página %d de %s (Frame %d)", 
                         query_id, pagina->numero_pagina, tabla->file_tag, pagina->frame_donde_esta);
                
                void* puntero_a_datos = administrador_memoria->memoria_principal + (pagina->frame_donde_esta * tam_pag);
                escribir_pagina_en_storage(tabla->file_tag, pagina->numero_pagina, puntero_a_datos, query_id);
                
                pagina->bit_modificado = false;
            }
        }
    }
}

int memoria_flush_file(char* file_tag, int query_id) {
    t_tabla_de_paginas* tabla = buscar_tabla_de_paginas(administrador_memoria, file_tag);
    
    if (tabla == NULL) return -1; 

    log_info(logger_worker, "Query %d: FLUSH de %s", query_id, file_tag);
    int errores = 0;

    for(int j = 0; j < list_size(tabla->paginas); j++) {
        t_pagina* pagina = list_get(tabla->paginas, j);
        
        if(pagina->bit_presencia && pagina->bit_modificado) {
            log_warning(logger_worker, "Query %d: Flusheando página %d de %s (Frame %d)", 
                      query_id, pagina->numero_pagina, tabla->file_tag, pagina->frame_donde_esta);
            
            void* puntero_a_datos = administrador_memoria->memoria_principal + (pagina->frame_donde_esta * administrador_memoria->tam_pagina);
            
            if (escribir_pagina_en_storage(tabla->file_tag, pagina->numero_pagina, puntero_a_datos, query_id) != 0) {
            errores++;
            } else {
            pagina->bit_modificado = false;
            }
        } 
    } 

    if (errores > 0) return -1;
    return 0;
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

// ==================================================================
//                  COMUNICACIÓN CON STORAGE
// ==================================================================

void* leer_pagina_de_storage(char* file_tag, int nro_pagina, int query_id) {
    op_code op = OP_STORAGE_PEDIR_BLOQUE;
    send(fd_storage, &op, sizeof(op_code), 0);
    send(fd_storage, &query_id, sizeof(int), 0);
    send(fd_storage, &nro_pagina, sizeof(int), 0);

    int len = strlen(file_tag) + 1;
    send(fd_storage, &len, sizeof(int), 0);
    send(fd_storage, file_tag, len, 0);

    int status = 0;
    if (recv(fd_storage, &status, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger_worker, "Storage desconectado al recibir status.");
        abortar_query_actual = 1;
        return NULL;
    }

    if (status != 0) {   // ERROR desde Storage
        log_error(logger_worker, "Storage devolvió ERROR al pedir página.");
        abortar_query_actual = 1;
        return NULL;
    }

    void* datos = malloc(block_size);

    // --- VALIDACIÓN DE CORTE DE STORAGE ---
    int bytes_recibidos = recv(fd_storage, datos, block_size, MSG_WAITALL);
    if (bytes_recibidos <= 0) {
        log_error(logger_worker, "Error crítico: El Storage cerró la conexión o falló.");
        free(datos);
        abortar_query_actual = 1;
        return NULL;
    }

    return datos;
}

int escribir_pagina_en_storage(char* file_tag, int nro_pagina, void* datos, int query_id) {
    op_code op = OP_STORAGE_ENVIAR_BLOQUE;
    send(fd_storage, &op, sizeof(op_code), 0);
    send(fd_storage, &query_id, sizeof(int), 0);
    send(fd_storage, &nro_pagina, sizeof(int), 0);
    
    int len = strlen(file_tag) + 1;
    send(fd_storage, &len, sizeof(int), 0);
    send(fd_storage, file_tag, len, 0);
    
    send(fd_storage, datos, block_size, 0); 

    // HANDSHAKE DE ESCRITURA: Esperamos el OK o ERROR
    int respuesta = 0;
    if (recv(fd_storage, &respuesta, sizeof(int), MSG_WAITALL) <= 0) {
        log_error(logger_worker, "Error: Storage se desconectó.");
        return -1;
    }

    if (respuesta != RESP_OK) { // Asumimos RESP_OK es lo correcto
        log_error(logger_worker, "Error: Storage rechazó la escritura (COMMITED/FULL).");
        return -1;
    }

    return 0;
}

// ==================================================================
//                  LÓGICA DE MEMORIA VIRTUAL (MMU)
// ==================================================================

t_pagina* obtener_pte_y_manejar_page_fault(char* file_tag_str, int numero_pagina, int query_id) {
    t_tabla_de_paginas* tabla = buscar_tabla_de_paginas(administrador_memoria, file_tag_str);
    if (tabla == NULL) {
        tabla = crear_tabla_de_paginas(administrador_memoria, file_tag_str);
    }
    
    t_pagina* pagina = buscar_pagina_en_tabla(tabla, numero_pagina);
    if (pagina == NULL) {
        pagina = crear_pagina_en_tabla(tabla, numero_pagina);
    }
    
    if (!pagina->bit_presencia) {
        // Page Fault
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
    
    log_info(logger_worker, "Query %d: Acceso a Memoria Interna. Aplicando retardo %d ms.", query_id, retardo_memoria);
    usleep(retardo_memoria * 1000); 

    pagina->bit_uso = 1; 
    lru_tiempos[pagina->frame_donde_esta] = ++lru_contador;
    
    return pagina;
}

void atender_page_fault(t_pagina* pagina_pte, char* file_tag_str, int query_id) {
    char* temp_str = strdup(file_tag_str);
    char* file_log = strtok(temp_str, ":");
    char* tag_log = strtok(NULL, ":");
    
    int frame_libre = buscar_frame_libre(administrador_memoria);
    
    if (frame_libre == -1) {
        log_warning(logger_worker, "Query %d: Memoria llena. Buscando víctima para reemplazo.", query_id);
        frame_libre = ejecutar_algoritmo_reemplazo(query_id, file_log, tag_log, pagina_pte->numero_pagina);
    }
    
    void* datos_del_storage = leer_pagina_de_storage(file_tag_str, pagina_pte->numero_pagina, query_id);
    
    if (abortar_query_actual || datos_del_storage == NULL) {
        free(temp_str);
        return; // Salimos sin tocar memoria
    }
    
    void* direccion_frame = administrador_memoria->memoria_principal + (frame_libre * administrador_memoria->tam_pagina);
    memcpy(direccion_frame, datos_del_storage, administrador_memoria->tam_pagina);
    
    administrador_memoria->tabla_de_frames[frame_libre].esta_libre = false;
    administrador_memoria->tabla_de_frames[frame_libre].pagina_asignada = pagina_pte;
    
    pagina_pte->bit_presencia = 1;
    pagina_pte->bit_modificado = 0; 
    pagina_pte->bit_uso = 1;        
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

// CLOCK-M
if (strcmp(algoritmo, "CLOCK-M") == 0) {
        log_info(logger_worker, "Ejecutando CLOCK-M. Puntero al inicio: %d", administrador_memoria->puntero_clock);
        while (frame_victima == -1) {
            // Paso 1: Buscar (0,0)
            for (int i = 0; i < administrador_memoria->cant_frames_total; i++) {
                int idx = (administrador_memoria->puntero_clock + i) % administrador_memoria->cant_frames_total;
                t_pagina* pag = administrador_memoria->tabla_de_frames[idx].pagina_asignada;
                if (pag->bit_uso == 0 && pag->bit_modificado == 0) {
                    frame_victima = idx;
                    administrador_memoria->puntero_clock = (idx + 1) % administrador_memoria->cant_frames_total;
                    break;
                }
            }
            if (frame_victima != -1) break;

            // Paso 2: Buscar (0,1) y bajar U
            for (int i = 0; i < administrador_memoria->cant_frames_total; i++) {
                int idx = (administrador_memoria->puntero_clock + i) % administrador_memoria->cant_frames_total;
                t_pagina* pag = administrador_memoria->tabla_de_frames[idx].pagina_asignada;
                if (pag->bit_uso == 0 && pag->bit_modificado == 1) {
                    frame_victima = idx;
                    administrador_memoria->puntero_clock = (idx + 1) % administrador_memoria->cant_frames_total;
                    break;
                }
                if (pag->bit_uso == 1) pag->bit_uso = 0;
            }
        }
    }
    // LRU
    else if (strcmp(algoritmo, "LRU") == 0) {
        int tiempo_mas_viejo = -1;
        for (int i = 0; i < administrador_memoria->cant_frames_total; i++) {
            if (!administrador_memoria->tabla_de_frames[i].esta_libre) {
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
    
        if(escribir_pagina_en_storage(pagina_victima->tabla_asociada->file_tag, 
                                      pagina_victima->numero_pagina, 
                                      administrador_memoria->memoria_principal + (frame_victima * administrador_memoria->tam_pagina),
                                      query_id) != 0)
        {
            log_error(logger_worker, "Falló swap-out de víctima. Abortando.");
            abortar_query_actual = 1;
            free(temp_victima);
            return -1;
        }
    }
    
    log_info(logger_worker, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s", 
             query_id, frame_victima, file_viejo, tag_viejo);

    pagina_victima->bit_presencia = 0;
    pagina_victima->bit_modificado = 0;
    pagina_victima->bit_uso = 0;
    pagina_victima->frame_donde_esta = -1;
    
    administrador_memoria->tabla_de_frames[frame_victima].esta_libre = true;
    
    free(temp_victima);
    return frame_victima;
}

// ==================================================================
//                  LECTURA / ESCRITURA DE BYTES
// ==================================================================

void* memoria_leer_bytes(char* file_tag, int dir_logica, int tamanio, int query_id) {
    void* buffer = malloc(tamanio);
    int bytes_leidos = 0;
    int tam_pag = administrador_memoria->tam_pagina;

    while (bytes_leidos < tamanio) {
        int dir_actual = dir_logica + bytes_leidos;
        int nro_pagina = dir_actual / tam_pag;
        int desplazamiento = dir_actual % tam_pag;

        t_pagina* pagina = obtener_pte_y_manejar_page_fault(file_tag, nro_pagina, query_id);

        if (pagina == NULL || abortar_query_actual) {
            log_error(logger_worker, "Cancelando lectura de memoria por error previo.");
            free(buffer);
            return NULL; 
        }
        
        int bytes_a_leer = tam_pag - desplazamiento;
        if (bytes_a_leer > (tamanio - bytes_leidos)) {
            bytes_a_leer = tamanio - bytes_leidos;
        }

        int nro_frame = pagina->frame_donde_esta;
        void* dir_fisica = administrador_memoria->memoria_principal + (nro_frame * tam_pag) + desplazamiento;
        
        memcpy(buffer + bytes_leidos, dir_fisica, bytes_a_leer);
        
        char* valor_log = malloc(bytes_a_leer + 1);
        memcpy(valor_log, (char*)buffer + bytes_leidos, bytes_a_leer);
        valor_log[bytes_a_leer] = '\0';

        log_info(logger_worker, "Query %d: Acción: LEER - Dirección Física: %p - Valor: %s", query_id, dir_fisica, valor_log);
        free(valor_log);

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

        t_pagina* pagina = obtener_pte_y_manejar_page_fault(file_tag, nro_pagina, query_id);

        if (pagina == NULL || abortar_query_actual) {
            log_error(logger_worker, "Cancelando escritura de memoria por error previo.");
            return;
        }

        int bytes_a_escribir = tam_pag - desplazamiento;
        if (bytes_a_escribir > (tamanio - bytes_escritos)) {
            bytes_a_escribir = tamanio - bytes_escritos;
        }

        int nro_frame = pagina->frame_donde_esta;
        void* dir_fisica = administrador_memoria->memoria_principal + (nro_frame * tam_pag) + desplazamiento;
        
        memcpy(dir_fisica, contenido + bytes_escritos, bytes_a_escribir);
        
        char* valor_str = strndup((char*)contenido + bytes_escritos, bytes_a_escribir);
        log_info(logger_worker, "Query %d: Acción: ESCRIBIR - Dirección Física: %p - Valor: %s", query_id, dir_fisica, valor_str);
        free(valor_str);
        
        bytes_escritos += bytes_a_escribir;
        pagina->bit_modificado = 1;
        pagina->bit_uso = 1;
    }
}