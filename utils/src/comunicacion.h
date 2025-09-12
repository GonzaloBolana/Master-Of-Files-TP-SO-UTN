#ifndef SRC_UTILS_INCLUDE_COMUNICACION_H_
#define SRC_UTILS_INCLUDE_COMUNICACION_H_

#include<stdio.h>
#include<stdlib.h>
#include<sys/socket.h>
#include<signal.h>
#include<unistd.h>
#include<netdb.h>
#include<commons/log.h>
#include<commons/collections/list.h>
#include<string.h>

//Codigos de operación.
typedef enum
{
	MENSAJE,
	PAQUETE
}op_code; 

//Buffer (Empaqueta)
typedef struct
{
	int size;
	void* stream;
} t_buffer;

//Paquete.
typedef struct
{
	op_code codigo_operacion;
	t_buffer* buffer;
} t_paquete;

extern t_log* logger;

void* recibir_buffer(int*, int);
//Funciones cliente.
int crear_conexion(char* ip, char* puerto);
char enviar_mensaje(char* mensaje, int socket_cliente);

void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio);
void enviar_paquete(t_paquete* paquete, int socket_cliente);
void liberar_conexion(int socket_cliente);
void eliminar_paquete(t_paquete* paquete);



//Funciones para el servidor
int iniciar_servidor(char *puerto, t_log *logger);
int esperar_cliente(int socket_servidor, t_log* logger);

t_list* recibir_paquete(int);
char* recibir_mensaje(int socket_cliente, t_log *logger);
op_code recibir_operacion(int);




#endif 
