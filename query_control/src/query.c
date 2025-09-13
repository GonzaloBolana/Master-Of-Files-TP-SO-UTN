#include <query.h>
#include <../../utils/src/comunicacion.h>
t_log *logger_query;
t_config* config_query;

int main(int argc, char* argv[])
{

/*	
	if (argc < 4) {
        printf("Uso: %s [archivo_config] [archivo_query] [prioridad]\n", argv[0]);
    }


	char* path_config = argv[1];
    char* path_query = argv[2];
    int prioridad = atoi(argv[3]);
*/
	int conexion;
	int num=1;
	/* ---------------- LOGGING ---------------- */
	logger_query= iniciar_logger("Query.log", "QUERY-LOG", 1, LOG_LEVEL_INFO);
	log_info(logger_query, "QUERY-LOG Inicializado");
	config_query= iniciar_config("cliente-query.config");

	//t_config *config=iniciar_config("cliente-query.config");

    char* ip_master = config_get_string_value(config_query, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_query, "PUERTO_MASTER");


	conexion = crear_conexion(ip_master, puerto_master, logger_query);
	 if (conexion == -1) {
        log_error(logger_query, "No se pudo conectar al Master en %s:%s. Abortanding.", ip_master, puerto_master);
        terminar_programa(conexion, logger_query, config_query);
        return -1;
    }

	log_info(logger_query, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);

	int tipo = 2;  // le avisa al master "che, soy un query"

     send(conexion, &tipo, sizeof(int), 0);

	log_info(logger_query, "## Solicitud de envio de Query: %s, prioridad: %d", config_query, num);

   send(conexion, config_query, strlen(config_query) + 1, 0); // envia el path
   send(conexion, &num,sizeof(int),0); //despues envia la prioridad


	terminar_programa(conexion, logger_query, config_query);
	
	return 0;

}