#include <../../utils/src/comunicacion.h>

t_log* logger_worker;
t_config* config_worker;
void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id);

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
    int retardo_memoria = config_get_int_value(config_worker,"RETARDO_MEMORIA"); 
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


    //LE envio el id al master
    int id_worker=1; //cada id es unico
     send(fd_master, &id_worker, sizeof(int),0);
    log_info(logger_worker,"ID enviado, esperando confirmación");

    while(1) {
    // 1. Espera a que el Master envíe un paquete    
    op_code codigo = recibir_operacion(fd_master);

        if (codigo != QUERY_INSTRUCCION) {
            log_error(logger_worker, "Se esperaba un paquete de instrucciones, se recibió el código: %d", codigo);
            continue; // Espera al siguiente mensaje válido
        }

    //Recibe paquetes en orden correcto
    t_list* instrucciones = recibir_paquete(fd_master);
    int prioridad, query_id;
    recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
    recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);

    log_info(logger_worker, "## Query %d: Recibidas %d instrucciones con prioridad %d.",
             query_id, list_size(instrucciones), prioridad);

    // 3. Ejecuta las instrucciones desde la lista, no desde un archivo
    ejecutar_instrucciones(instrucciones, fd_master, query_id);

    // 4. Libera la memoria para la siguiente query
    list_destroy_and_destroy_elements(instrucciones, free);

    }
    terminar_programa(fd_master, logger_worker, config_worker);

    return 0;
}

    //Aca el master le deberia enviar la info del query
    /*
    char* path_query = recibir_mensaje(fd_master, logger_worker); 
    if (path_query == NULL) {
        log_error(logger_worker, "Error al recibir path de Query desde Master");
        terminar_programa(fd_master, logger_worker, config_worker);
        return 1;
    }

    int prioridad;
    int query_id;
    recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
    recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);

    log_info(logger_worker, "## Query %d: Se recibe la Query. El path de operaciones es: %s - Prioridad: %d",
             query_id, path_query, prioridad);

    void ejecutar_query(path_query, fd_master, query_id);

    free(path_query);
*/

void ejecutar_instrucciones(t_list* instrucciones, int socket_master, int query_id)
{
    for (int i = 0; i < list_size(instrucciones); i++) {
        char* linea = (char*)list_get(instrucciones, i);

        log_info(logger_worker, "## Query %d: EXEC - PC: %d - %s", query_id, i, linea);

        if (strncmp(linea, "READ", 4) == 0) {
            char* argumento = linea + 5; // Asume el formato "READ <argumento>"
            char mensaje_respuesta[256];
            snprintf(mensaje_respuesta, sizeof(mensaje_respuesta), "LECTURA:%s:ValorSimulado", argumento);
            
            // SIEMPRE usa tu función de paquetes para responder
            enviar_mensaje(mensaje_respuesta, socket_master); 
        }

        // Agrega aquí la lógica para otras instrucciones como CREATE, WRITE, etc.

        usleep(300000); // Simula que está trabajando
    }
    
    // Notifica al Master que la query terminó, usando un paquete
    enviar_mensaje("FINALIZADA:OK", socket_master);
    log_info(logger_worker, "## Query %d: Finalizada.", query_id);
}
/*
void ejecutar_query(const char* path_query, int socket_master, int query_id)
{
    FILE* f = fopen(path_query, "r"); //abrir el archivo en modo lectura
    if (!f) {
        log_error(logger_worker, "No se pudo abrir el archivo de Query: %s", path_query);
        enviar_mensaje("FIN|ERROR:No se pudo abrir archivo", socket_master);
        return;
    }

    char linea[256];
    int contador = 0;//me va a decir que linea esta leyendo
    while (fgets(linea, sizeof(linea), f)) {
        linea[strcspn(linea, "\r\n")] = 0;
        if (strlen(linea) == 0) continue;
        log_info(logger_worker, "## Query %d: FETCH - Contador de Programa: %d - %s", query_id, contador, linea);

        if (strncmp(linea, "READ", 4) == 0) {
            char* argumento = linea + 5;
            char mensaje[256];
            snprintf(mensaje, sizeof(mensaje), "LECTURA|%s|ValorSimulado", argumento);
            enviar_mensaje(mensaje, socket_master);
            log_info(logger_worker, "## Query %d: - Instrucción realizada: %s", query_id, linea);
        } else {
            log_info(logger_worker, "## Query %d: - Instrucción realizada: %s", query_id, linea);
        }

        contador++;
        usleep(300000); //para que el worker se tome su tiempo en "ejecutar"
    }
    fclose(f);
    enviar_mensaje("FIN|Ejecución completada correctamente", socket_master);
}
*/