#ifndef STORAGE_H
#define STORAGE_H

#include <stdio.h>
#include <stdlib.h>
#include <commons/string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <time.h>
#include <commons/config.h>
#include <commons/log.h>
#include <stdint.h>
#include <stddef.h>
#include <commons/bitarray.h>
#include <sys/mman.h>
#include <pthread.h>
#include <commons/crypto.h>

#include <../src/comunicacion.h>
#include <../src/estructuras.h>

typedef struct {
    int fd;
    int id;
} t_worker_info;

extern t_config* config_storage;
extern t_log* logger_storage;
extern char* punto_montaje;
extern int block_size; 
extern int blocks_count;

extern t_bitarray* g_bitmap;
extern pthread_mutex_t mutex_bitmap;
extern pthread_mutex_t mutex_metada;
extern t_config* blocks_hash_config;
extern char* path_hash_index;

void* atender_cliente_hilo(void* socket_ptr);
void procesar_operacion_worker(int fd_worker);
char* recibir_cadena_del_worker(int socket_fd);

void storage_fs_init(char* punto_montaje, t_log* logger);

int crear_file_tag(const char* nombre_file, const char* tag, int query_id);
int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size, int query_id);
int escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos, int query_id);
void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag, int query_id);


int crear_tag(char* f_orig, char* t_orig, char* t_dest, int query_id);
int marcar_commit(char* nombre_file, char* tag, int query_id);
void eliminar_tag(char* nombre_file, char* tag, int query_id);


void mkdir_recursive(const char *path);
void aplicar_retardo_operacion();
void aplicar_retardo_acceso_bloque();

#endif 
