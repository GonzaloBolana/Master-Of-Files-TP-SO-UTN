#ifndef STORAGE_FS_H
#define STORAGE_FS_H

#include <stdint.h>
#include <stddef.h>
#include <commons/bitarray.h>
#include <../src/comunicacion.h>
#include <../src/estructuras.h>

int init_storage_structures(); 
int send_block_size_on_handshake(int cliente_fd); 

int reservar_bloque_fisico(); 
int liberar_bloque_fisico(int index);

int crear_file_tag(const char* nombre_file, const char* tag); //int o void?
int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size_bytes, int query_id);

int leer_bloque(int cliente_fd, const char* nombre_file, const char* tag, int bloque_logico, int query_id);
int escribir_bloque(int cliente_fd, const char* nombre_file, const char* tag, int bloque_logico, void* data, int query_id);

#endif 
