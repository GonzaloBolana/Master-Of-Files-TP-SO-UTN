#include <../../utils/src/comunicacion.h>
#include <estructuras.h>
#include <sys/select.h>

t_log* logger_worker;
t_config* config_worker;

t_memoria_worker* administrador_memoria; 
int retardo_memoria;

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial);

t_memoria_worker* inicializar_memoria(int tam_total_memoria, int tam_pagina);
bool hay_mensaje_en_socket(int socket_fd);
void memoria_flush_all(int query_id);

int main(int argc, char* argv[]) 
{
/*
   if (argc < 3) {
        printf("Error: Faltan argumentos. Uso: ./worker [config_path] [worker_id]\n");
        return EXIT_FAILURE;
    }
    char* config_path = argv[1];
    int id_worker = atoi(argv[2]);
 */
//int id_worker = atoi(argv[2]); // Por este tira Worker 0.
int id_worker;
printf("Darle un ID al worker (Elegí el num por orden de ejecucion 1 , 2 ... 32)":); //Esto es provisorio es a modo de prueba 
scanf("%d", &id_worker);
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
    ///int id_worker=1; //cada id es unico
    send(fd_master, &id_worker, sizeof(int), 0);
    log_info(logger_worker,"ID %d enviado, esperando confirmación", id_worker);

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

        int prioridad, query_id, pc_inicial;
        recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
        recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);
        recv(fd_master, &pc_inicial, sizeof(int), MSG_WAITALL);

        log_info(logger_worker, "## Query %d: Recibidas %d instrucciones con prioridad %d (PC inicial: %d).",
                 query_id, list_size(instrucciones), prioridad, pc_inicial);

        ejecutar_instrucciones(instrucciones, fd_master, query_id, pc_inicial);
        //list_destroy_and_destroy_elements(instrucciones, free);
    }
    terminar_programa(fd_master, logger_worker, config_worker);
    return 0;
}

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id, int pc_inicial)
{
    // Usamos el Program Counter que nos da el Master.
    for (int pc = pc_inicial; pc < list_size(instrucciones); pc++) {
        
        //Antes de ejecutar, chequeamos si el Master nos "echó".
        if (hay_mensaje_en_socket(socket_master)) {
            op_code op;
            recv(socket_master, &op, sizeof(op_code), 0); // Leer el mensaje

            //Desalojamos el worker del master
            if (op == MASTER_DESALOJAR) {
                log_warning(logger_worker, "## Query %d: Desalojada por Master. PC actual: %d", query_id, pc);
                memoria_flush_all(query_id);
                // Respondemos con nuestro PC
                op_code rta = WORKER_DESALOJADO_PC;
                send(socket_master, &rta, sizeof(op_code), 0);
                send(socket_master, &pc, sizeof(int), 0);
                
                // NO liberamos la lista, el Master la necesita.
                // Simplemente salimos de la función.
                return; 
            }
        }
        
        //Si no nos echaron, ejecutamos la instrucción actual
        char* linea = (char*)list_get(instrucciones, pc); // Usamos 'pc' como índice
        log_info(logger_worker, "## Query %d: EXEC - PC: %d - %s", query_id, pc, linea);
        
        if (strncmp(linea, "READ", 4) == 0) 
        {
        
            log_info(logger_worker, "Acceso a memoria (READ). Aplicando retardo de %d ms.", retardo_memoria);
            usleep(retardo_memoria * 1000); 

            // (Acá va tu lógica de memoria_leer(...) que hicimos antes)
            char* datos_leidos_simulados = "DATO_LEIDO_DE_MEMORIA"; // Simulación

            op_code rta_read = WORKER_DATO_LECTURA;
            send(socket_master, &rta_read, sizeof(op_code), 0);
            
            enviar_mensaje(datos_leidos_simulados, socket_master); 
        }
        else if (strncmp(linea, "WRITE", 5) == 0)
        {
            log_info(logger_worker, "Acceso a memoria (WRITE). Aplicando retardo de %d ms.", retardo_memoria);
            usleep(retardo_memoria * 1000); 

            // (Acá va tu lógica de memoria_escribir(...) que hicimos antes)
            // ...
        }
        else 
        {
            
            log_info(logger_worker, "## Query %d: - Instrucción (no-memoria) realizada: %s", query_id, linea);
        }
    }
    
    // 4. Si terminamos el FOR (Lógica de la Versión 1)
    log_info(logger_worker, "## Query %d: Finalizada (OK).", query_id);
    
    // Enviamos el OP_CODE de finalización
    op_code rta_fin = WORKER_FIN_OK;
    send(socket_master, &rta_fin, sizeof(op_code), 0);
    
    // Ahora que SÍ terminó, liberamos la memoria de las instrucciones
    list_destroy_and_destroy_elements(instrucciones, free);
}

/*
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

*/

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


bool hay_mensaje_en_socket(int socket_fd) {
    fd_set read_fds;
    FD_ZERO(&read_fds);
    FD_SET(socket_fd, &read_fds);
    
    struct timeval tv;
    tv.tv_sec = 0; // No esperar nada (0 segundos)
    tv.tv_usec = 0; // No esperar nada (0 microsegundos)
    
    // select() devuelve la cantidad de sockets listos (> 0 si hay datos)
    return select(socket_fd + 1, &read_fds, NULL, NULL, &tv) > 0;
}

// Busca todas las páginas "sucias" (modificadas) y las envía al Storage
void memoria_flush_all(int query_id) {
    log_info(logger_worker, "Query %d: FLUSH implícito por desalojo/fin.", query_id);
    int tam_pagina = administrador_memoria->tam_pagina;
    
    // 1. Recorremos TODAS las tablas de páginas
    for(int i = 0; i < list_size(administrador_memoria->lista_de_tablas_de_paginas); i++) {
        t_tabla_de_paginas* tabla = list_get(administrador_memoria->lista_de_tablas_de_paginas, i);
        
        // 2. Recorremos TODAS las páginas de esa tabla
        for(int j = 0; j < list_size(tabla->paginas); j++) {
            t_pagina* pagina = list_get(tabla->paginas, j);
            
            // 3. Si la página está en RAM y está "sucia" (modificada)
            if(pagina->bit_presencia && pagina->bit_modificado) {
                log_warning(logger_worker, "Query %d: Flusheando página %d de %s (Frame %d)", 
                         query_id, pagina->numero_pagina, tabla->file_tag, pagina->frame_donde_esta);
                
                // --- (Acá va tu lógica de envío a Storage) ---
                // void* puntero_a_datos = administrador_memoria->memoria_principal + (pagina->frame_donde_esta * tam_pagina);
                // enviar_pagina_a_storage(fd_storage, tabla->file_tag, pagina->numero_pagina, puntero_a_datos);
                // --- (Fin lógica Storage - SIMULACIÓN POR AHORA) ---
                
                pagina->bit_modificado = false; // La marcamos como "limpia"
            }
        }
    }
}