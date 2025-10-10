#include <query.h>
#include <../../utils/src/comunicacion.h>

/* 
COMANDO PARA DEBUGGEAR DEBAJO:
./bin/query_control ./src/archivo_config ./src/demo.qry 5 
*/

t_log *logger_query;
t_config* config_query;

int main(int argc, char* argv[])
{
	char* archivo_config;
    char* archivo_query;
    int prioridad;

    // Si no se pasan argumentos → modo debug
    if (argc < 4) {
        printf("⚙️  Modo debug activado (sin argumentos)\n");
        archivo_config = "./src/archivo_config";
        archivo_query  = "./src/demo.qry";
        prioridad      = 5;
    } else {
        archivo_config = argv[1]; 
        archivo_query  = argv[2];
        prioridad      = atoi(argv[3]);
    }
	//DESPUES DESCOMENTAR
	// if (argc < 4) {
    //     printf("Uso: %s [archivo_config] [archivo_query] [prioridad]\n", argv[0]);
	// 	return EXIT_FAILURE;
    // }
	
	// char* archivo_config = argv[1]; 
    // char* archivo_query = argv[2];
    // int prioridad = atoi(argv[3]);

	//Iniciando logger
	logger_query = iniciar_logger("Query.log", "QUERY-LOG", 1, LOG_LEVEL_INFO);
	config_query = iniciar_config("archivo_config");

	// Estaba antes pero nunca se usan 
	// log_info(logger_query, "QUERY-LOG Inicializado");
	// t_config *config=iniciar_config("cliente-query.config");

    char* ip_master = config_get_string_value(config_query, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_query, "PUERTO_MASTER");
	char* log_level = config_get_string_value(config_query, "LOG_LEVEL");

	log_info(logger_query, "Archivo config leido correctamente. IP=%s, PUERTO=%s, LOG_LEVEL=%s", 
		ip_master, puerto_master, log_level);

	//Conectando con master
	int conexion_master = crear_conexion(ip_master, puerto_master, logger_query);
	if (conexion_master != -1) 
	{
	
	log_info(logger_query, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
        
    }else
	{
		log_error(logger_query, "No se pudo conectar al Master");
        return EXIT_FAILURE;
	}
	
	//Avisa al master tipo de cliente 2 (2 = query)
	int tipo = 2;
    send(conexion_master, &tipo, sizeof(int), 0);

	//Enviar path al query
	send(conexion_master, archivo_query, 256, 0);
/*
	t_paquete* paquete = crear_paquete(MENSAJE);
	agregar_a_paquete(paquete, archivo_query, strlen(archivo_query)+1); // incluimos \0
	enviar_paquete(paquete, conexion_master);
	eliminar_paquete(paquete);
*/
	send(conexion_master, &prioridad, sizeof(int), 0);
	
	log_info(logger_query, "## Solicitud de envio de Query: %s, prioridad: %d", archivo_query, prioridad);

	//Loop de espera de mensaje del master

	while(1){
		char* mensaje = recibir_mensaje(conexion_master, logger_query);
		if (mensaje == NULL){
			log_error(logger_query, "Se cerro la conexion con el Master");
			break;
		}

		if (strcmp(mensaje, "QUERY_ASSIGNED") == 0){
			log_info(logger_query, "Query aisgnado al Worker");
		} else if (strncmp(mensaje, "LECTURA", 8) == 0){
			char file[64], contenido[128];
			sscanf(mensaje, "LECTURA:%63[^:]:%127[^\n]", file, contenido);
			log_info(logger_query, "## Lectura realizada: Archivo <%s>, contenido: <%s>", file, contenido);
		} else if (strncmp(mensaje, "FINALIZADA:", 11) == 0) {
            char motivo[128];
            sscanf(mensaje, "FINALIZADA:%127[^\n]", motivo);
            log_info(logger_query, "## Query Finalizada - %s", motivo);
            free(mensaje);
            break;
		}

		free(mensaje);
	}

	terminar_programa(conexion_master, logger_query, config_query);

	return 0;
}