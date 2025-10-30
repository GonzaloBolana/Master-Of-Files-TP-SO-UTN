#include <../../utils/src/comunicacion.h>
#include <estructuras.h>

t_log* logger_worker;
t_config* config_worker;

t_memoria_worker* administrador_memoria; 
int retardo_memoria;

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id);

t_memoria_worker* inicializar_memoria(int tam_total_memoria, int tam_pagina);

int main(int argc, char* argv[]) 
{
 
  logger_worker = iniciar_logger("Worker.log", "WORKER-LOG", 1, LOG_LEVEL_INFO); //REVISAR, quizas deberia ser universal
  log_info(logger_worker, "WORKER-LOG Inicializado");
  config_worker = iniciar_config("worker.config");


  // Obtenemos la config
    char* ip_master = config_get_string_value(config_worker, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_worker, "PUERTO_MASTER");

    char * ip_storage = config_get_string_value(config_worker,"IP_STORAGE");
    char * puerto_storage = config_get_string_value(config_worker,"PUERTO_STORAGE");
    int tam_memoria = config_get_int_value(config_worker,"TAM_MEMORIA");
    retardo_memoria = config_get_int_value(config_worker,"RETARDO_MEMORIA"); 
    char * algorithm_reempl = config_get_string_value(config_worker,"ALGORITMO_REEMPLAZO");
    char * path_queries = config_get_string_value(config_worker,"PATH_QUERIES");

    


    int fd_storage = crear_conexion(ip_storage, puerto_storage, logger_worker);
    if(fd_storage == -1) {
        log_error(logger_worker, "No se pudo conectar al Storage");
        return 1;
    }else if(fd_storage == 0)
    {
        log_info(logger_worker, "## Se pudo conectar al Storage");
    }

    //recibir el tamaño del bloque 
    int block_size; //variable local para guardar el tam
     recv(fd_storage, &block_size, sizeof(int), MSG_WAITALL);
    log_info(logger_worker, ">> BLOCK_SIZE recibido: %d", block_size);
    //nota interna: el handshaker donde va? 

    // --- ¡AÑADIR INICIALIZACIÓN DE MEMORIA! ---
    // Creamos nuestro "Administrador de Memoria" con el malloc único
    administrador_memoria = inicializar_memoria(tam_memoria, block_size);
    if (administrador_memoria == NULL) {
        log_error(logger_worker, "No se pudo inicializar la memoria. Abortando.");
        // (Aquí deberías liberar fd_storage, config, logger, etc.)
        return EXIT_FAILURE;
    }
    log_info(logger_worker, "Memoria principal (malloc único) creada: %d frames de %d bytes c/u.", 
             administrador_memoria->cant_frames_total, administrador_memoria->tam_pagina);

    //NOs conectamos al masster

    int fd_master= crear_conexion(ip_master, puerto_master, logger_worker);
    if(fd_master == -1) {
        log_error(logger_worker, "No se pudo conectar al Master, que lastima :C");
        terminar_programa(fd_master, logger_worker, config_worker);
        return 1;
    }
    log_info(logger_worker, ">> Master conectado!");

    //Para que el master pueda saber que quien se conecta es un worker, le envia un entero
    int tipo= 1;
    send(fd_master, &tipo, sizeof(int),0);


    //Le envio el id al master
    int id_worker=1; //cada id es unico
     send(fd_master, &id_worker, sizeof(int),0);
    log_info(logger_worker,"ID enviado, esperando confirmación");

    while(1) {
        op_code codigo = recibir_operacion(fd_master);
        if (codigo == -1) {
            log_error(logger_worker, "Se perdió la conexión con el Master. Terminando Worker.");
            break;
        }
        if (codigo != QUERY_INSTRUCCION) {
            log_error(logger_worker, "Se esperaba un paquete de instrucciones, se recibió el código: %d", codigo);
            continue; // Espera al siguiente mensaje válido
        }

        t_list* instrucciones = recibir_paquete(fd_master);
        int prioridad, query_id;
        recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
        recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);

        log_info(logger_worker, "## Query %d: Recibidas %d instrucciones con prioridad %d.",
                 query_id, list_size(instrucciones), prioridad);

        ejecutar_instrucciones(instrucciones, fd_master, query_id);
        list_destroy_and_destroy_elements(instrucciones, free);
    }
    terminar_programa(fd_master, logger_worker, config_worker);
    return 0;
}

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id)
{
    for (int i = 0; i < list_size(instrucciones); i++) {
        char* linea = (char*)list_get(instrucciones, i);

        log_info(logger_worker, "## Query %d: EXEC - PC: %d - %s", query_id, i, linea);

        if (strncmp(linea, "READ", 4) == 0) {

            log_info(logger_worker, "Acceso a memoria (READ). Aplicando retardo de %d ms.", retardo_memoria);
            usleep(retardo_memoria * 1000); // Convertir ms a microsegundos


            char* argumento = linea + 5; // Asume el formato "READ <argumento>"
            char mensaje_respuesta[256];
            snprintf(mensaje_respuesta, sizeof(mensaje_respuesta), "LECTURA:%s:ValorSimulado", argumento);
            
            // SIEMPRE usa la función de paquetes para responder
            enviar_mensaje(mensaje_respuesta, socket_master); 
        }
        else if (strncmp(linea, "WRITE", 5) == 0)
        {
            // ¡Es ESCRITURA! Aplicamos retardo de memoria.
            log_info(logger_worker, "Acceso a memoria (WRITE). Aplicando retardo de %d ms.", retardo_memoria);
            usleep(retardo_memoria * 1000); // Convertir ms a microsegundos

            // --- ¡Aca va LA LÓGICA DEL PAGE FAULT! ---
        }
        else 
        {
            // No es READ ni WRITE (ej: CREATE, END), no aplica retardo de MEMORIA.
            log_info(logger_worker, "## Query %d: - Instrucción (no-memoria) realizada: %s", query_id, linea);
        }

        // Agrega aquí la lógica para otras instrucciones como CREATE, WRITE, etc.

        //usleep(300000); // Simula que está trabajando
    }
    
    // Notifica al Master que la query terminó, usando un paquete
    enviar_mensaje("FINALIZADA:OK", socket_master);
    log_info(logger_worker, "## Query %d: Finalizada.", query_id);
}


t_memoria_worker* inicializar_memoria(int tam_total_memoria, int tam_pagina) {
    if (tam_pagina <= 0) {
        log_error(logger_worker, "Error: Tamaño de página (block_size) no puede ser 0 o negativo.");
        return NULL;
    }

    t_memoria_worker* admin_memoria = malloc(sizeof(t_memoria_worker));
    if (admin_memoria == NULL) {
        log_error(logger_worker, "Error al alocar memoria para el struct t_memoria_worker.");
        return NULL;
    }

    // --- 1. El ÚNICO MALLOC para los datos ---
    admin_memoria->memoria_principal = malloc(tam_total_memoria);
    if (admin_memoria->memoria_principal == NULL) {
        log_error(logger_worker, "Error: malloc no pudo alocar %d bytes para la memoria principal.", tam_total_memoria);
        free(admin_memoria);
        return NULL;
    }
    // Opcional: Limpiar la memoria para evitar basura
    memset(admin_memoria->memoria_principal, 0, tam_total_memoria);

    // --- 2. Configurar parámetros ---
    admin_memoria->tam_pagina = tam_pagina;
    admin_memoria->cant_frames_total = tam_total_memoria / tam_pagina;
    admin_memoria->puntero_clock = 0; // Para el algoritmo de reemplazo

    // --- 3. Inicializar la Tabla de Frames Físicos ---
    // Usamos calloc para que todos los frames arranquen en 0 (esta_libre = false, punteros = NULL)
    admin_memoria->tabla_de_frames = calloc(admin_memoria->cant_frames_total, sizeof(t_frame_info));
    if (admin_memoria->tabla_de_frames == NULL) {
        log_error(logger_worker, "Error: calloc no pudo alocar la tabla de frames.");
        free(admin_memoria->memoria_principal);
        free(admin_memoria);
        return NULL;
    }
    
    // Marcamos todos los frames como libres
    for (int i = 0; i < admin_memoria->cant_frames_total; i++) {
        admin_memoria->tabla_de_frames[i].esta_libre = true;
    }

    // --- 4. Inicializar la Lista de Tablas de Páginas (Virtual) ---
    admin_memoria->lista_de_tablas_de_paginas = list_create();

    return admin_memoria;
}
