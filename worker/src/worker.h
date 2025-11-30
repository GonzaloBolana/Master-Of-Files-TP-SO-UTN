#ifndef WORKER_H
#define WORKER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <commons/log.h>
#include <commons/config.h>
#include <commons/collections/list.h>

// Incluimos tus estructuras compartidas
#include <../src/comunicacion.h>
#include <../src/estructuras.h>

extern t_log* logger_worker;
extern t_config* config_worker;

extern int fd_storage;    
extern int fd_master;
extern int block_size;
extern int retardo_memoria;
extern char* path_queries;

// Flag de Control de Errores
extern int abortar_query_actual;

// Variables globales de Memoria
extern t_memoria_worker* administrador_memoria;
extern int* lru_tiempos;
extern int lru_contador;

t_list* leer_script_del_disco(char* nombre_archivo);
void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial);
bool hay_mensaje_en_socket(int socket_fd);


t_memoria_worker* inicializar_memoria(int tam_total, int tam_pag);

// --- Funciones de Acceso a Memoria (MMU) ---
void* memoria_leer_bytes(char* file_tag, int dir_logica, int tamanio, int query_id);
void memoria_escribir_bytes(char* file_tag, int dir_logica, int tamanio, void* contenido, int query_id);

// --- Funciones de Administración de Memoria ---
void memoria_flush_file(char* file_tag, int query_id);
void memoria_flush_all(int query_id);
void memoria_invalidar_tabla(char* file_tag, int query_id);

// --- Funciones Internas de Paginación y Storage ---
void* leer_pagina_de_storage(char* file_tag, int nro_pagina, int query_id);
void escribir_pagina_en_storage(char* file_tag, int nro_pagina, void* datos, int query_id);

// --- Helpers de Tablas y Algoritmos ---
t_pagina* obtener_pte_y_manejar_page_fault(char* file_tag_str, int numero_pagina, int query_id);
void atender_page_fault(t_pagina* pagina_pte, char* file_tag_str, int query_id);
int ejecutar_algoritmo_reemplazo(int query_id, char* file_nuevo, char* tag_nuevo, int pag_nueva);
int buscar_frame_libre(t_memoria_worker* admin);

// Helpers de Estructuras (si los tenés separados)
t_tabla_de_paginas* buscar_tabla_de_paginas(t_memoria_worker* admin, char* file_tag);
t_tabla_de_paginas* crear_tabla_de_paginas(t_memoria_worker* admin, char* file_tag);
t_pagina* buscar_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina);
t_pagina* crear_pagina_en_tabla(t_tabla_de_paginas* tabla, int numero_pagina);


#endif 