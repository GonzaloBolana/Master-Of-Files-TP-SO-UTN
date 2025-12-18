#ifndef SRC_UTILS_INCLUDE_ESTRUCTURAS_H_
#define SRC_UTILS_INCLUDE_ESTRUCTURAS_H_

#include<commons/collections/list.h>

typedef struct {
    char* comando;     
    char* tabla;      
    int parametro1;   
    char* parametro2;  
} t_instruccion;

typedef enum {
    MENSAJE,                
    PAQUETE,                
    QUERY_INSTRUCCION,      
    MASTER_DESALOJAR,      
    WORKER_DATO_LECTURA,    
    WORKER_FIN_OK,          
    WORKER_DESALOJADO_PC,    
    OP_CREATE,
    OP_TRUNCATE,
    OP_COMMIT,
    OP_DELETE,
    OP_TAG,
    OP_STORAGE_PEDIR_BLOQUE,   
    OP_STORAGE_ENVIAR_BLOQUE,  
    RESP_OK,
    RESP_ERROR,
    WORKER_ERROR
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

typedef enum { 
	FIFO, PRIORIDADES
} t_algoritmoPlanificacion;

typedef struct {
    int fd;
    int id;
    int size;
} t_args_worker;

typedef struct {
	int size;
	void* stream;
} t_buffer;

typedef struct {
	op_code codigo_operacion;
	t_buffer* buffer;
} t_paquete;

// ESTRUCTURAS PARA LA MEMORIA VIRTUAL DEL WORKER
typedef struct {
    char* file_tag;       
    t_list* paginas;      
} t_tabla_de_paginas;

typedef struct {
    int numero_pagina;    
    bool bit_presencia;    
    bool bit_uso;          
    bool bit_modificado;   
    int frame_donde_esta; 
    t_tabla_de_paginas* tabla_asociada; 
} t_pagina;


typedef struct {
    bool esta_libre;
    t_tabla_de_paginas* tabla_dueña; 
    t_pagina* pagina_asignada;
} t_frame_info;

typedef struct {
    void* memoria_principal;     
    int tam_pagina;             
    int cant_frames_total;      
    t_frame_info* tabla_de_frames;   
    t_list* lista_de_tablas_de_paginas; 
    int puntero_clock;         
} t_memoria_worker;

#endif 
