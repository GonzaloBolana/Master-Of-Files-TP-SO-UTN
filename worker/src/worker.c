#include <../../utils/src/comunicacion.h>

int main(int argc, char* argv[]) 
{
 
  t_log* logger_woker = iniciar_logger("Worker.log", "WORKER-LOG", 1, LOG_LEVEL_INFO);
  log_info(logger_woker, "WORKER-LOG Inicializado");
  t_config* config_worker = iniciar_config("worker.config");


  // Obtenemos la config
    char* ip_master = config_get_string_value(config_worker, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_worker, "PUERTO_MASTER");
    char * ip_storage = config_get_string_value(config_worker,"IP_STORAGE");
    char * puerto_storage = config_get_string_value(config_worker,"PUERTO_STORAGE");
    char * tam_memoria = config_get_int_value(config_worker,"TAM_MEMORIA");
    char * retardo_memoria = config_get_int_value(config_worker,"RETARDO_MEMORIA"); 
    char * algorithm_reempl = config_get_string_value(config_worker,"ALGORITMO_REEMPLAZO");
    char * path_queries = config_get_string_value(config_worker,"PATH_QUERIES");


    int fd_storage = crear_conexion(ip_storage, puerto_storage, logger_woker);
    if(fd_storage == -1) {
        log_error(logger_woker, "No se pudo conectar al Storage");
        return 1;
    }else if(fd_storage == 0)
    {
        log_info(logger_woker, "## Se pudo conectar al Storage");
    }

    //recibir el tamaño del bloque 
    int block_size; //variable local para guardar el tam
     recv(fd_storage, &block_size, sizeof(int), MSG_WAITALL);
    log_info(logger_woker, ">> BLOCK_SIZE recibido: %d", block_size);
    //nota interna: el handshaker donde va? 

    //NOs conectamos al masster

    int fd_master= crear_conexion(ip_master, puerto_master, logger_woker);
    if(fd_master == -1) {
        log_error(logger_woker, "No se pudo conectar al Master, que lastima :C");
        return 1;
    }
    log_info(logger_woker, ">> Master conectado!");

    //Para que el master pueda saber que quien se conecta es un worker, le envia un entero
    int tipo= 1;
    send(fd_master, &tipo, sizeof(int),0);


//LE envio el id al master
  int id_worker=1; //cada id es unico
     send(fd_master, &id_worker, sizeof(int),0);
log_info(logger_woker,"ID enviado, esperando confirmación");

//Aca el master le deberia enviar la info del query
char* path_query = recibir_mensaje(fd_master, logger_woker); // usa tu utils/comunicacion.c
    if (path_query == NULL) {
        log_error(logger_woker, "Error al recibir path de Query desde Master");
        close(fd_storage);
        close(fd_master);
        log_destroy(logger_woker);
        return 1;
    }
int prioridad;
    int query_id;
    recv(fd_master, &prioridad, sizeof(int), MSG_WAITALL);
    recv(fd_master, &query_id, sizeof(int), MSG_WAITALL);

 log_info(logger_woker, "## Query %d: Se recibe la Query. El path de operaciones es: %s - Prioridad: %d",
             query_id, path_query, prioridad);

    free(path_query);

    close(fd_storage);
    close(fd_master);
    log_destroy(logger_woker);
    return 0;

}
