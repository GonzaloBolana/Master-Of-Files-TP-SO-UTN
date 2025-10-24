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

//Codigos de operación.

typedef struct {
    char* comando;     // Ej: "WRITE", "CREATE", "DELETE"
    char* tabla;       // Ej: "MATERIAS:BASE"
    int parametro1;    // Ej: 0 (o -1 si no aplica)
    char* parametro2;  // Ej: "SISTEMAS_OPERATIVOS" o NULL
} t_instruccion;

typedef enum
{
	//Generales
	MENSAJE,
	PAQUETE, 
	//Para Query
	QUERY_INSTRUCCION, 
	QUERY_RESULTADO,
	//Para Worker
	WORKER_STATUS, 
	WORKER_FIN
}op_code; 

typedef enum {
	CREATE,
	TRUNCATE,
	WRITE,
	READ,
	TAG,
	COMMIT,
	FLUSH,
	DELETE,
	END
} t_operacion;

/*
typedef enum {
	READY, EXEC, EXIT
} t_estado;
*/

typedef enum { //FIFO y Prioridades con Aging.
	FIFO, PCA
} t_algoritmoPlanificacion;

typedef struct {
    int fd;
    int id;
    int size;
} t_args_worker;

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
