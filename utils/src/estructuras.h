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
    // --- Generales ---
    MENSAJE,                // Para enviar strings simples (ej: "FINALIZADA:OK")
    PAQUETE,                // Para enviar colecciones (ej: la lista de instrucciones)

    // --- Del Master al Worker ---
    QUERY_INSTRUCCION,      // El paquete inicial que envía el Master con las instrucciones
    MASTER_DESALOJAR,       // Orden del Master al Worker para que detenga la query
    
    // --- Del Worker al Master ---
    WORKER_DATO_LECTURA,    // El Worker devuelve el resultado de un READ
    WORKER_FIN_OK,          // El Worker avisa que la query terminó exitosamente
    WORKER_DESALOJADO_PC,    // El Worker avisa que fue desalojado y devuelve su PC
    
    OP_CREATE,
    OP_TRUNCATE,
    OP_COMMIT,
    OP_DELETE,
    OP_TAG,
    
    // Para Paginación (Worker <-> Storage)
    OP_STORAGE_PEDIR_BLOQUE,   // Worker le pide un bloque al Storage (Page Fault)
    OP_STORAGE_ENVIAR_BLOQUE,  // Worker le manda un bloque al Storage (Página sucia)
    // --- Del Storage al Worker (Respuestas) ---
    RESP_OK,
    RESP_ERROR,
    WORKER_ERROR,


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
	FIFO, PRIORIDADES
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

// La tabla de un archivo (ej: "FILE:BASE")  
typedef struct {
    char* file_tag;        // "FILE:BASE", "FILE:DATOS", etc.
    t_list* paginas;       // Es una lista que contiene t_pagina*
} t_tabla_de_paginas;

// Esta es una página virtual (la entrada en la "libreta de direcciones")
typedef struct {
    int numero_pagina;     // El ID de esta página (0, 1, 2, ...).
    
    // --- BITS DE ESTADO ---
    bool bit_presencia;    // (P) ¿Está en la RAM (en el malloc) ahora mismo?
    bool bit_uso;          // (U) ¿Se usó (leyó o escribió) recientemente? (Para el reemplazo)
    bool bit_modificado;   // (M) ¿Se escribió? (Dirty bit, para saber si hay que guardarla en Storage)
    
    // --- MAPEO FÍSICO ---
    int frame_donde_esta;  // ¿En qué N° de marco (de 0 a cantidad_total_de_marcos-1) está?
                           // (-1 si bit_presencia es false).
    t_tabla_de_paginas* tabla_asociada; // Puntero a la tabla dueña (para saber el file_tag)
} t_pagina;


typedef struct {
    bool esta_libre;
    // Punteros para saber quién lo ocupa (vital para el reemplazo)
    t_tabla_de_paginas* tabla_dueña; 
    t_pagina* pagina_asignada;
} t_frame_info;


// Esta es la gran estructura que contiene todo tu sistema de memoria.
typedef struct {
    // --- La Memoria Física ---
    void* memoria_principal;      // El puntero a tu gran malloc().
    int tam_pagina;             // El tamaño de cada página/frame (viene del Storage).
    int cant_frames_total;      // La cantidad total de frames en tu malloc.
    
    // Un array de t_frame para saber el estado de cada marco físico.
    t_frame_info* tabla_de_frames;   // Tendrá [cant_frames_total] posiciones.

    // --- La Memoria Virtual ---
    // Tu lista de "archivos abiertos" en memoria.
    t_list* lista_de_tablas_de_paginas; // Es una t_list* que contiene t_tabla_de_paginas*.
    
    // --- Puntero para CLOCK ---
    int puntero_clock;          // Un índice (de 0 a cant_frames_total-1) 
                                // que apunta al último frame revisado por CLOCK.

} t_memoria_worker;


#endif 