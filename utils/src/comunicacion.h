#ifndef SRC_UTILS_INCLUDE_COMUNICACION_H_
#define SRC_UTILS_INCLUDE_COMUNICACION_H_

#include<stdio.h>
#include<stddef.h>
#include<stdlib.h>
#include<sys/socket.h>
#include<signal.h>
#include<unistd.h>
#include<netdb.h> 
#include<commons/log.h>
#include<commons/string.h>
#include<commons/config.h>
#include<readline/readline.h>
#include<commons/collections/list.h>
#include<string.h>
#include<assert.h>
#include<estructuras.h>

extern t_log* logger;
extern t_config* config;

t_log *iniciar_logger(char *nombreArchivo, char *nombreProceso, bool consolaActiva, t_log_level nivelLog);
t_config *iniciar_config(char *direccion_config);
void terminar_programa(int conexion, t_log *logger, t_config *config);

void* recibir_buffer(int*, int);
//Funciones cliente.
int crear_conexion(char* ip, char* puerto, t_log* logger);
void enviar_mensaje(char* mensaje, int socket_cliente);

void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio);
void enviar_paquete(t_paquete* paquete, int socket_cliente);
void liberar_conexion(int socket_cliente);
void eliminar_paquete(t_paquete* paquete);
t_paquete* crear_paquete(op_code codigo);



//Funciones para el servidor
int iniciar_servidor(char *puerto, t_log *logger);
int esperar_cliente(int socket_servidor, t_log* logger);

t_list* recibir_paquete(int);
char* recibir_mensaje(int socket_cliente, t_log *logger);
op_code recibir_operacion(int);


//SERIALIZACION.

t_list* recibir_instrucciones(int socket_cliente);
void agregar_instruccion_a_paquete(t_paquete* paquete, t_instruccion* instruccion);

#endif 
