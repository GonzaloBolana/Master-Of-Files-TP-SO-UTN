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


    int server_master = iniciar_servidor(puerto_escucha, logger_master);
    if(server_master != -1)
    {
        log_info(logger_master,"Esperando a que se conecten clientes...");
        esperar_cliente(server_master, logger_master);
    }

}
