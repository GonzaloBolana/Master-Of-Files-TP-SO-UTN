#include <query.h>
#include <../../utils/src/comunicacion.h>

int main(int argc, char* argv[]){
	
	if (argc < 4) {
        printf("Uso: %s [archivo_config] [archivo_query] [prioridad]\n", argv[0]);
        return EXIT_FAILURE;
    }

	int conexion;
	char *ip;
	char *puerto;
	char *valor;

	char* path_config = argv[1];
    char* path_query = argv[2];
    int prioridad = atoi(argv[3]);
	/* ---------------- LOGGING ---------------- */
	t_log *logger= iniciar_logger("Query.log", "Query", 1, LOG_LEVEL_INFO);
	t_config* config= iniciar_config(path_config);

	//t_config *config=iniciar_config("cliente-query.config");

    char* ip_master = config_get_string_value(config, "IP_MASTER");
    char* puerto_master = config_get_string_value(config, "PUERTO_MASTER");



	/* ---------------- ARCHIVOS DE CONFIGURACION ---------------- */

	// Usando el config creado previamente, leemos los valores del config y los
	// dejamos en las variables 'ip', 'puerto' y 'valor'
	
	// Loggeamos el valor de config
	log_info(logger, "VALOR leido de la config: %s", valor);

	/* ---------------- LEER DE CONSOLA ---------------- */

	leer_consola(logger);

	/*---------------------------------------------------PARTE 3-------------------------------------------------------------*/

	// ADVERTENCIA: Antes de continuar, tenemos que asegurarnos que el servidor esté corriendo para poder conectarnos a él

	// Creamos una conexión hacia el servidor
	conexion = crear_conexion(ip_master, puerto_master, logger);
	 if (conexion == -1) {
        log_error(logger, "No se pudo conectar al Master en %s:%s. Abortanding.", ip_master, puerto_master);
        terminar_programa(conexion, logger, config);
        return EXIT_FAILURE;
    }

	log_info(logger, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);

	int tipo = 2;  // le avisa al master "che, soy un query"

     send(conexion, &tipo, sizeof(int), 0);

	log_info(logger, "## Solicitud de envio de Query: %s, prioridad: %d", path_query, prioridad);

   send(conexion, path_query, strlen(path_query) + 1, 0); // envia el path
   send(conexion, &prioridad,sizeof(int),0); //despues envia la prioridad



	// Enviamos al servidor el valor de CLAVE como mensaje
	enviar_mensaje(valor, conexion);
	// Armamos y enviamos el paquete
	paquete(conexion);

	terminar_programa(conexion, logger, config);
	 return EXIT_SUCCESS;

	/*---------------------------------------------------PARTE 5-------------------------------------------------------------*/
	// Proximamente
}

/*t_log *iniciar_logger(void)
{
	t_log *nuevo_logger;

	return nuevo_logger;
}

t_config *iniciar_config(void)
{
	t_config *nuevo_config;

	nuevo_config = config_create("cliente.config");

	return nuevo_config;
}

void leer_consola(t_log *logger)
{
	char *leido;

	// La primera te la dejo de yapa
	leido = readline("> ");
	log_info(logger, leido);
	// El resto, las vamos leyendo y logueando hasta recibir un string vacío
	while (strcmp(leido, "\0") != 0)
	{
		free(leido);
		leido = readline("> ");
		log_info(logger, leido);
	}

	// ¡No te olvides de liberar las lineas antes de regresar!
	free(leido);
}

void paquete(int conexion)
{
	// Ahora toca lo divertido!
	char *leido = NULL;
	t_paquete *paquete = crear_paquete();

	// Leemos y esta vez agregamos las lineas al paquete
	leido = readline("> ");
	while (strcmp(leido, "") != 0)
	{
		agregar_a_paquete(paquete, leido, strlen(leido) + 1);
		free(leido);
		leido = readline("> ");
	}

	// ¡No te olvides de liberar las líneas y el paquete antes de regresar!
	free(leido);

	enviar_paquete(paquete, conexion);

	eliminar_paquete(paquete);
}*/

void terminar_programa(int conexion, t_log *logger, t_config *config)
{
	log_destroy(logger);
	config_destroy(config);
	liberar_conexion(conexion);
	/* Y por ultimo, hay que liberar lo que utilizamos (conexion, log y config)
	  con las funciones de las commons y del TP mencionadas en el enunciado */
}

//#end_if