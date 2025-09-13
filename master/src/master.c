#include <../../utils/src/comunicacion.h>

t_log* logger_master; //Chequear bien el tema de los extenr logger y config. Porque globalmente no me funciono con logger y config.
t_log* config_master;

int main()
{


logger_master = iniciar_logger("Master.log", "MASTER-LOG", 1, LOG_LEVEL_INFO);
log_info(logger_master, "MASTER-LOG Inicializado");
config_master = iniciar_config("cliente-master.config");

    char** puerto_escucha = config_get_string_value(config_master, "PUERTO_ESCUCHA");
    //char* algoritmo_planificacion = config_get_string_value(config_master, "ALGORITMO_PLANIFICACION");
   //char* tiempo_aging = config_get_string_value(config_master, "TIEMPO_AGING");
   static int query_id_global = 0;     // numero de querys conectados
   

    int server_master = iniciar_servidor(puerto_escucha, logger_master);
    if(server_master != -1)
    {
        log_info(logger_master,"Esperando a que se conecten clientes...");
        esperar_cliente(server_master, logger_master);
    }
    while (1){
        int cliente_fd = esperar_cliente(server_master, logger_master);
        if(cliente_fd == -1){
            log_error(logger_master, "Error al aceptar aceptar al cliente");
            continue;
        }

        int tipo;
        recv(cliente_fd, &tipo, sizeof(int), MSG_WAITALL);

        if(tipo==1){ //significa que se conecto un worker
        int worker_id;
        recv(cliente_fd, &worker_id, sizeof(int),MSG_WAITALL);
        log_info(logger_master, "Conectado al worker %d", worker_id);
 
        }
        else if (tipo == 2) { 
    char path_query[256];  //nota interna: temporal, hay que evaluar si a futuro conviene que sea mas grande 
    int prioridad;

     recv(cliente_fd, path_query, sizeof(path_query), MSG_WAITALL);
     recv(cliente_fd, &prioridad, sizeof(int), MSG_WAITALL);

    int query_id = query_id_global++;
    

    log_info(logger_master,
        "## Se conectó un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d.",
        path_query, prioridad, query_id);
        
    }

}
