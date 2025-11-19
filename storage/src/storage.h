#ifndef STORAGE_H
#define STORAGE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

#include <../src/comunicacion.h>
#include <../src/estructuras.h>

extern t_config* config_storage;
extern t_log* logger_storage;
extern char* punto_montaje;
extern int block_size;
extern t_bitarray* g_bitmap;
extern pthread_mutex_t mutex_bitmap;

int init_storage_structures(); 
int send_block_size_on_handshake(int cliente_fd); 

int reservar_bloque_fisico(); 
int liberar_bloque_fisico(int index);

int crear_file_tag(const char* nombre_file, const char* tag); //int o void?
int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size_bytes, int query_id);

int leer_bloque(int cliente_fd, const char* nombre_file, const char* tag, int bloque_logico, int query_id);
int escribir_bloque(int cliente_fd, const char* nombre_file, const char* tag, int bloque_logico, void* data, int query_id);

void mkdir_recursive(const char *path);


void storage_fs_init(char* punto_montaje, int block_size, t_log* logger);
void crear_tag(char* file_origen, char* tag_origen, char* tag_dest);
void eliminar_tag(char* nombre_file, char* tag);
void marcar_commit(char* nombre_file, char* tag);
void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag);
int reservar_bloque_libre();
void escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos);
#endif 
