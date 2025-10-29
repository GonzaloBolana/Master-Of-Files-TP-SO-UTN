#ifndef SRC_UTILS_INCLUDE_ESTRUCTURAS_H_
#define SRC_UTILS_INCLUDE_ESTRUCTURAS_H_

#include<commons/collections/list.h>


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
} op_code; 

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


// ESTRUCTURAS PARA LA MEMORIA VIRTUAL DEL WORKER

// Esta es una página virtual (la entrada en la "libreta de direcciones")
typedef struct {
    int numero_pagina;  // El "ID" de la página (0, 1, 2...)
    // Mapeo
    bool bit_presencia;    // ¿Está en la memoria física (el malloc)?
    int frame_donde_esta;  // ¿En qué "marco" (frame) de la memoria física está?
    // Algoritmo de reemplazo
    bool bit_uso;
    bool bit_modificado;
} t_pagina;


// La tabla de un archivo (ej: "FILE:BASE")  
typedef struct {
    char* file_tag;        // "FILE:BASE", "FILE:DATOS", etc.
    t_list* paginas;       // Es una lista que contiene t_pagina*
} t_tabla_de_paginas;


#endif 